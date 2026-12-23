#!/usr/bin/env python3
"""Offline app-packaging smoke tests using only made-up resources and a fake executable."""

import ctypes
import errno
import importlib.util
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


SCRIPT = Path(__file__).resolve().parents[1] / "packaging/macos/native/metal4_app.py"
SPEC = importlib.util.spec_from_file_location("metal4_app", SCRIPT)
APP = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(APP)

# The names and selectors allow the existing native-Metal audit to run against
# a harmless synthetic executable. It prints the launch contract and exits.
FAKE = r'''
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
void g3_submit(void) {} void g3_set_vs(void) {} void g3_set_ps(void) {}
void g3_walk(void) {} void g3_tile_offsets(void) {} void runtime_memory_dma(void) {}
#ifdef BAD_RENDERER
void vkCmdDraw(void) {}
#endif
@interface G3Screen : NSObject
- (void)drawGuest:(id)a slot:(id)b error:(id)c;
@end
@implementation G3Screen
- (void)drawGuest:(id)a slot:(id)b error:(id)c {}
@end
@interface G3MetalReplay : NSObject
- (void)submit:(id)a reason:(id)b error:(id)c;
@end
@implementation G3MetalReplay
- (void)submit:(id)a reason:(id)b error:(id)c {}
@end
@interface G3Timeline : NSObject
- (void)early:(id)a;
- (void)feedback:(id)a error:(id)b;
@end
@implementation G3Timeline
- (void)early:(id)a {}
- (void)feedback:(id)a error:(id)b {}
@end
@interface G3MetalPipelines : NSObject
- (void)pipelineForKey:(id)a descriptor:(id)b error:(id)c;
@end
@implementation G3MetalPipelines
- (void)pipelineForKey:(id)a descriptor:(id)b error:(id)c {}
@end
__attribute__((used)) static const char *operations[] = {
    "newMTL4CommandQueue", "setArgumentTable:atStages:", "useResidencySet:",
    "newCommandAllocator", "beginCommandBufferWithAllocator:", "addFeedbackHandler:",
    "newSharedEvent", "signalEvent:value:", "barrierAfterQueueStages:beforeStages:visibilityOptions:"
};
int main(int argc, char **argv) {
    char cwd[4096];
    if (!getcwd(cwd, sizeof(cwd))) return 2;
    printf("cwd=%s\n", cwd);
    printf("window=%s\n", getenv("G3_MAC_WINDOW") ?: "<unset>");
    printf("capture=%s\n", getenv("G3_CAPTURE_MISSING") ?: "<unset>");
    printf("gpu-user=%s\n", getenv("GOW3_GPU_USER_DIR") ?: "<unset>");
    printf("benchmark=%s\n", getenv("G3_BENCH_NO_AUTO_CAPTURE") ?: "<unset>");
    printf("frames=%s\n", getenv("G3_HOST_FRAMES") ?: "<unset>");
    printf("interval=%s\n", getenv("G3_CAPTURE_INTERVAL") ?: "<unset>");
    printf("argc=%d\n", argc);
    for (int i = 1; i < argc; i++) printf("arg%d=%s\n", i, argv[i]);
    return 0;
}
'''


class RomCopy(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="gow3-rom-copy-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.source = self.root / "source with spaces.img"
        self.destination = self.root / "rom.img"
        self.source.write_bytes(b"small synthetic ROM")
        self.source.chmod(0o640)
        os.utime(self.source, ns=(1_600_000_000_000_000_000, 1_600_000_000_000_000_000))

    @unittest.skipUnless(sys.platform == "darwin", "requires macOS clonefile")
    def test_native_clone_is_independently_writable(self):
        if not APP.clone_file(self.source, self.destination):
            self.skipTest("temporary filesystem does not support clonefile")
        self.assertNotEqual(self.source.stat().st_ino, self.destination.stat().st_ino)
        self.assertEqual(self.destination.read_bytes(), self.source.read_bytes())
        self.destination.write_bytes(b"modified clone")
        self.assertEqual(self.source.read_bytes(), b"small synthetic ROM")
        self.source.write_bytes(b"modified original")
        self.assertEqual(self.destination.read_bytes(), b"modified clone")

    @unittest.skipUnless(sys.platform == "darwin", "requires macOS clonefile")
    def test_clone_errors_fall_back_to_copy2(self):
        for error in (errno.EXDEV, errno.ENOTSUP, errno.EPERM):
            with self.subTest(error=error):
                self.destination.unlink(missing_ok=True)

                def fail_clone(*_args):
                    ctypes.set_errno(error)
                    return -1

                function = mock.Mock(side_effect=fail_clone)
                library = mock.Mock(clonefile=function)
                with mock.patch.object(APP.ctypes, "CDLL", return_value=library), \
                     mock.patch.object(APP.shutil, "copy2", wraps=shutil.copy2) as copy:
                    APP.copy_rom(self.source, self.destination)
                function.assert_called_once_with(os.fsencode(self.source), os.fsencode(self.destination), 0)
                copy.assert_called_once_with(self.source, self.destination)
                self.assertEqual(self.destination.read_bytes(), self.source.read_bytes())
                self.assertEqual(self.destination.stat().st_mtime_ns, self.source.stat().st_mtime_ns)
                self.assertEqual(self.destination.stat().st_mode & 0o777, self.source.stat().st_mode & 0o777)
                self.destination.write_bytes(b"changed copy")
                self.assertEqual(self.source.read_bytes(), b"small synthetic ROM")

    def test_existing_file_or_symlink_is_never_overwritten(self):
        for symlink in (False, True):
            with self.subTest(symlink=symlink):
                if symlink:
                    self.destination.symlink_to(self.source)
                else:
                    self.destination.write_bytes(b"keep")
                with mock.patch.object(APP, "clone_file") as clone:
                    with self.assertRaises(FileExistsError):
                        APP.copy_rom(self.source, self.destination)
                clone.assert_not_called()
                self.assertEqual(self.source.read_bytes(), b"small synthetic ROM")
                if not symlink:
                    self.assertEqual(self.destination.read_bytes(), b"keep")
                self.destination.unlink()

    def test_failed_clone_with_destination_does_not_overwrite_it(self):
        def fail_with_destination(_source, destination):
            destination.write_bytes(b"keep")
            return False

        with mock.patch.object(APP, "clone_file", side_effect=fail_with_destination), \
             mock.patch.object(APP.shutil, "copy2") as copy:
            with self.assertRaises(FileExistsError):
                APP.copy_rom(self.source, self.destination)
        copy.assert_not_called()
        self.assertEqual(self.destination.read_bytes(), b"keep")

    def test_failed_fallback_cleans_only_new_app(self):
        output = self.root / "new.app"

        def fail_copy(_source, destination):
            destination.write_bytes(b"partial")
            raise OSError("copy interrupted")

        with mock.patch.object(APP, "check_inputs"), \
             mock.patch.object(APP, "clone_file", return_value=False), \
             mock.patch.object(APP.shutil, "copy2", side_effect=fail_copy):
            with self.assertRaisesRegex(OSError, "copy interrupted"):
                APP.build(self.source, self.source, self.root, self.source, output)
        self.assertFalse(output.exists())
        self.assertEqual(self.source.read_bytes(), b"small synthetic ROM")


@unittest.skipUnless(sys.platform == "darwin", "requires native Apple signing and toolchain")
class LocalAppSmoke(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.compiled = tempfile.TemporaryDirectory(prefix="gow3-fake-play-")
        folder = Path(cls.compiled.name)
        source = folder / "fake.m"
        source.write_text(FAKE)
        cls.binary = folder / "fake-play-test"
        cls.bad_binary = folder / "bad-play-test"
        base = ["xcrun", "--sdk", "macosx", "clang", "-arch", "arm64", "-fobjc-arc",
                "-framework", "Foundation", source]
        subprocess.run([*base, "-o", cls.binary], check=True)
        subprocess.run([*base, "-DBAD_RENDERER", "-o", cls.bad_binary], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.compiled.cleanup()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="gow3-app-test-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name) / "path with spaces"
        self.root.mkdir()
        self.root = self.root.resolve()
        self.rom = self.root / "rom source.img"
        self.rom.write_bytes(b"fake game volume")
        self.shaders = self.root / "shader source.img"
        self.shaders.write_bytes(b"fake shader volume")
        self.game = self.root / "source Game"
        self.game.mkdir()
        (self.game / "Pair.plist").write_bytes(plistlib.dumps({"play": True}))
        for name in ("boot-linked.bin", "content.bin", "patches.bin"):
            (self.game / name).write_bytes(("fake " + name).encode())
        (self.game / "nested").mkdir()
        (self.game / "nested/note").write_text("local fixture")
        self.app = self.root / "My local game.app"

    def package(self, binary=None, output=None):
        return subprocess.run([sys.executable, "-B", SCRIPT, "--play-test", binary or self.binary,
                               "--rom", self.rom, "--shaders", self.shaders, "--bundle", self.game,
                               "--output", output or self.app], capture_output=True, text=True)

    def test_build_and_launch_fake_in_isolated_home(self):
        result = self.package()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        contents = self.app / "Contents"
        resources = contents / "Resources"
        self.assertEqual((resources / "rom.img").read_bytes(), self.rom.read_bytes())
        self.assertEqual((resources / "shaders.img").read_bytes(), self.shaders.read_bytes())
        self.assertEqual((resources / "Game/nested/note").read_text(), "local fixture")
        self.assertEqual(plistlib.loads((contents / "Info.plist").read_bytes())["CFBundleExecutable"],
                         "GOW3Launcher")
        subprocess.run(["codesign", "--verify", "--deep", "--strict", self.app], check=True)
        arch = subprocess.check_output(["xcrun", "lipo", "-archs", contents / "MacOS/GOW3Launcher"], text=True)
        self.assertEqual(arch.split(), ["arm64"])
        home = self.root / "fake home"
        home.mkdir()
        env = dict(os.environ, HOME=str(home), G3_MAC_WINDOW="0", GOW3_GPU_USER_DIR="/wrong/save",
                   G3_HOST_FRAMES="1", G3_CAPTURE_INTERVAL="1", G3_BENCH_NO_AUTO_CAPTURE="1")
        env.pop("G3_CAPTURE_MISSING", None)
        result = subprocess.run([contents / "MacOS/GOW3Launcher"], env=env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        got = dict(line.split("=", 1) for line in result.stdout.splitlines())
        support = home / "Library/Application Support/GOW3-Metal4"
        user = support / "User"
        self.assertTrue(user.is_dir())
        self.assertEqual(got["cwd"], str(support / "Work"))
        self.assertEqual(got["window"], "1")
        self.assertEqual(got["capture"], "1")
        self.assertEqual(got["gpu-user"], str(user))
        self.assertEqual([got[k] for k in ("benchmark", "frames", "interval")], ["<unset>"] * 3)
        self.assertEqual(got["argc"], "6")
        self.assertEqual([got["arg%d" % i] for i in range(1, 6)], [
            str(resources / "rom.img"), str(resources / "shaders.img"),
            str(resources / "Game/Pair.plist"), str(resources / "Game"), str(user)])

    def test_existing_app_is_never_overwritten(self):
        self.app.mkdir()
        sentinel = self.app / "keep"
        sentinel.write_text("untouched")
        result = self.package()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("already exists", result.stderr)
        self.assertEqual(sentinel.read_text(), "untouched")
        self.assertEqual([p.name for p in self.app.iterdir()], ["keep"])

    def test_invalid_play_or_bundle_is_rejected_before_output(self):
        result = self.package(binary=self.bad_binary)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.app.exists())
        old_binary = self.root / "old-play-test"
        fake_bytes = self.binary.read_bytes()
        self.assertIn(b"G3_MAC_WINDOW\0", fake_bytes)
        old_binary.write_bytes(fake_bytes.replace(b"G3_MAC_WINDOW\0", b"G3_OLD_WINDOW\0"))
        result = self.package(binary=old_binary)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("lacks G3_MAC_WINDOW", result.stderr)
        self.assertFalse(self.app.exists())
        (self.game / "Pair.plist").write_bytes(plistlib.dumps({"play": False}))
        result = self.package()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("play build", result.stderr)
        self.assertFalse(self.app.exists())

    def test_symlinks_and_output_inside_bundle_are_rejected(self):
        (self.game / "link").symlink_to(self.rom)
        result = self.package()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("regular files", result.stderr)
        self.assertFalse(self.app.exists())
        (self.game / "link").unlink()
        result = self.package(output=self.game / "nested.app")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("inside the input bundle", result.stderr)
        self.assertFalse((self.game / "nested.app").exists())


if __name__ == "__main__":
    unittest.main()

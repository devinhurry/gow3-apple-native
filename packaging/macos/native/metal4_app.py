#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Make a private, local Mac Metal 4 test app from already-built inputs.

No game or shader build is performed. The images and bundle are copied into
the app, so the resulting app contains private game-derived data.
"""

import argparse
import ctypes
import errno
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
import sys
import tempfile


# Reuse the same native GNM / Metal 4 audit as the existing play-test linker.
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "ios"))
from metal_guard import check_graphics  # noqa: E402


LAUNCHER = r'''
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    @autoreleasepool {
        NSString *root = NSBundle.mainBundle.bundlePath;
        NSString *resources = [root stringByAppendingPathComponent:@"Contents/Resources"];
        NSString *program = [root stringByAppendingPathComponent:@"Contents/MacOS/play-test"];
        NSString *bundle = [resources stringByAppendingPathComponent:@"Game"];
        const char *homeEnv = getenv("HOME");
        NSString *home = homeEnv && *homeEnv ? [[NSFileManager defaultManager]
            stringWithFileSystemRepresentation:homeEnv length:strlen(homeEnv)] : NSHomeDirectory();
        if (!home || ![home isAbsolutePath]) {
            fprintf(stderr, "Cannot determine home directory\n");
            return 1;
        }
        NSString *support = [home stringByAppendingPathComponent:@"Library/Application Support/GOW3-Metal4"];
        NSString *work = [support stringByAppendingPathComponent:@"Work"];
        NSString *user = [support stringByAppendingPathComponent:@"User"];
        NSFileManager *files = NSFileManager.defaultManager;
        NSError *error = nil;
        if (![files createDirectoryAtPath:work withIntermediateDirectories:YES attributes:nil error:&error] ||
            ![files createDirectoryAtPath:user withIntermediateDirectories:YES attributes:nil error:&error] ||
            chdir(work.fileSystemRepresentation) != 0 ||
            setenv("G3_MAC_WINDOW", "1", 1) != 0 ||
            // Preserve the missing draw's offline conversion inputs locally
            // in Work. No file is created on a supported draw.
            setenv("G3_CAPTURE_MISSING", "1", 0) != 0 ||
            setenv("GOW3_GPU_USER_DIR", user.fileSystemRepresentation, 1) != 0) {
            fprintf(stderr, "Cannot prepare local test directory: %s\n", error.localizedDescription.UTF8String ?: "system error");
            return 1;
        }
        // A shell's replay settings must not stop or disable interactive input.
        unsetenv("G3_HOST_FRAMES");
        unsetenv("G3_CAPTURE_INTERVAL");
        unsetenv("G3_BENCH_NO_AUTO_CAPTURE");
        NSString *rom = [resources stringByAppendingPathComponent:@"rom.img"];
        NSString *shaders = [resources stringByAppendingPathComponent:@"shaders.img"];
        NSString *pair = [bundle stringByAppendingPathComponent:@"Pair.plist"];
        char *args[] = {(char *)program.fileSystemRepresentation, (char *)rom.fileSystemRepresentation,
                        (char *)shaders.fileSystemRepresentation, (char *)pair.fileSystemRepresentation,
                        (char *)bundle.fileSystemRepresentation, (char *)user.fileSystemRepresentation, NULL};
        execv(args[0], args);
        perror("Cannot start play-test");
        return 1;
    }
}
'''


def run(*args):
    subprocess.run(args, check=True)


def clone_file(source, destination):
    """Try macOS's copy-on-write clone; return False if it cannot be used."""
    if sys.platform != "darwin":
        return False
    try:
        clone = ctypes.CDLL(None, use_errno=True).clonefile
    except (AttributeError, OSError):
        return False
    clone.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int)
    clone.restype = ctypes.c_int
    if clone(os.fsencode(source), os.fsencode(destination), 0) == 0:
        return True
    error = ctypes.get_errno()
    if error == errno.EEXIST:
        raise FileExistsError(error, os.strerror(error), str(destination))
    return False


def copy_rom(source, destination):
    """Clone the ROM when possible; otherwise use the existing file copy."""
    if os.path.lexists(destination):
        raise FileExistsError(errno.EEXIST, os.strerror(errno.EEXIST), str(destination))
    if clone_file(source, destination):
        return
    # clonefile is atomic on supported filesystems. Never overwrite a file if
    # an unsupported filesystem or a concurrent creator left one behind.
    if os.path.lexists(destination):
        raise FileExistsError(errno.EEXIST, os.strerror(errno.EEXIST), str(destination))
    shutil.copy2(source, destination)


def check_binary(binary):
    """Reject a non-native, old, externally linked or non-Metal-4 replay."""
    arch = subprocess.check_output(["xcrun", "lipo", "-archs", binary], text=True).split()
    # A single slice makes the existing nm and selector checks unambiguous.
    if arch != ["arm64"]:
        raise ValueError("play-test must be a single ARM64 executable")
    header = subprocess.check_output(["xcrun", "otool", "-hv", binary], text=True)
    if not re.search(r"(?m)^MH_MAGIC_64\s+ARM64\s+\S+\s+\S+\s+EXECUTE\b", header):
        raise ValueError("play-test must be a Mach-O executable")
    target = subprocess.check_output(["xcrun", "vtool", "-show-build", binary], text=True)
    platforms = re.findall(r"(?m)^\s*platform\s+(\S+)\s*$", target)
    if platforms != ["MACOS"]:
        raise ValueError("play-test must target macOS")
    if b"G3_MAC_WINDOW\0" not in binary.read_bytes():
        raise ValueError("play-test lacks G3_MAC_WINDOW; rebuild the newer Mac play-test")
    dependencies = subprocess.check_output(["xcrun", "otool", "-L", binary], text=True).splitlines()[1:]
    for line in dependencies:
        dependency = line.strip().split(" (compatibility version", 1)[0]
        if not dependency.startswith(("/System/Library/", "/usr/lib/")):
            raise ValueError("play-test has a non-system dynamic dependency: " + dependency)
    link_map = binary.with_suffix(".map")
    check_graphics(binary, link_map if link_map.is_file() else None)


def check_inputs(rom, shaders, bundle, binary, output):
    for path, label in ((rom, "rom"), (shaders, "shaders"), (binary, "play-test")):
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(label + " must be a nonempty file: " + str(path))
    if not bundle.is_dir():
        raise ValueError("bundle must be a directory: " + str(bundle))
    if output.suffix.lower() != ".app":
        raise ValueError("output must end in .app")
    if os.path.lexists(output):
        raise ValueError("output already exists; choose a new path: " + str(output))
    if not output.parent.is_dir():
        raise ValueError("output parent directory does not exist")
    if output.resolve().is_relative_to(bundle):
        raise ValueError("output cannot be inside the input bundle")
    for root, dirs, files in os.walk(bundle, followlinks=False):
        for name in dirs + files:
            path = Path(root) / name
            if path.is_symlink() or not (path.is_file() or path.is_dir()):
                raise ValueError("bundle must contain only regular files and directories: " + str(path))
    for name in ("Pair.plist", "boot-linked.bin", "content.bin", "patches.bin"):
        path = bundle / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError("bundle is missing " + name)
    try:
        with (bundle / "Pair.plist").open("rb") as stream:
            pins = plistlib.load(stream)
    except (OSError, ValueError, plistlib.InvalidFileException) as exc:
        raise ValueError("invalid Pair.plist") from exc
    if not isinstance(pins, dict) or pins.get("play") is not True:
        raise ValueError("Pair.plist must be from a play build")
    check_binary(binary)


def build(rom, shaders, bundle, binary, output):
    rom, shaders, bundle, binary = (p.expanduser().resolve() for p in (rom, shaders, bundle, binary))
    output = output.expanduser().absolute()
    check_inputs(rom, shaders, bundle, binary, output)

    # mkdir is exclusive: even a concurrent creator or a dangling symlink wins.
    output.mkdir()
    try:
        contents = output / "Contents"
        macos = contents / "MacOS"
        resources = contents / "Resources"
        macos.mkdir(parents=True)
        resources.mkdir()
        copy_rom(rom, resources / "rom.img")
        shutil.copy2(shaders, resources / "shaders.img")
        shutil.copytree(bundle, resources / "Game")
        play = macos / "play-test"
        shutil.copy2(binary, play)
        play.chmod(play.stat().st_mode | stat.S_IRUSR | stat.S_IWUSR | stat.S_IXUSR)
        info = {
            "CFBundleName": "GOW3 Metal4 Local Test",
            "CFBundleDisplayName": "GOW3 Metal4 Local Test",
            "CFBundleIdentifier": "org.gow3.local-metal4-test",
            "CFBundleExecutable": "GOW3Launcher",
            "CFBundlePackageType": "APPL",
            "CFBundleVersion": "1",
            "CFBundleShortVersionString": "1.0",
            "LSMinimumSystemVersion": "26.0",
            "NSHighResolutionCapable": True,
        }
        with (contents / "Info.plist").open("wb") as stream:
            plistlib.dump(info, stream)
        with tempfile.TemporaryDirectory(prefix="gow3-metal4-launcher-") as folder:
            source = Path(folder) / "launcher.m"
            source.write_text(LAUNCHER)
            run("xcrun", "--sdk", "macosx", "clang", "-arch", "arm64", "-mmacosx-version-min=26.0",
                "-fobjc-arc", "-framework", "Foundation", source, "-o", macos / "GOW3Launcher")
        run("codesign", "--force", "--sign", "-", "--timestamp=none", play)
        run("codesign", "--force", "--sign", "-", "--timestamp=none", output)
        run("codesign", "--verify", "--deep", "--strict", output)
    except BaseException:
        shutil.rmtree(output)
        raise


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--play-test", type=Path, required=True, help="prelinked ARM64 Mac play-test")
    parser.add_argument("--rom", type=Path, required=True, help="local game image")
    parser.add_argument("--shaders", type=Path, required=True, help="local offline shader image")
    parser.add_argument("--bundle", type=Path, required=True, help="local play Game directory with Pair.plist")
    parser.add_argument("--output", type=Path, required=True, help="new .app path; never overwritten")
    args = parser.parse_args(argv)
    try:
        build(args.rom, args.shaders, args.bundle, args.play_test, args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, "Cannot package local Metal 4 app: " + str(exc) + "\n")
    print("Created local test app:", args.output)
    print("Private game-derived data is inside this app; do not redistribute it.")


if __name__ == "__main__":
    main()

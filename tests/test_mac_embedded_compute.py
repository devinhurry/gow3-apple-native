# SPDX-License-Identifier: GPL-2.0-or-later
"""Run each paired offline compute library through real Metal 4 and the Play VM."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / "packaging/ios"
sys.path.insert(0, str(IOS))


def paired_compute(image, pair, touchnx):
    import plistlib
    import prebake_index as index
    import shader_image
    from prebake_compute import PROGRAMS

    shader_image.read_native(touchnx, image, plistlib.loads(pair.read_bytes()))
    span = shader_image.resources(touchnx).dm_entries(image)[index.MEMBER]
    routes, objects = index.tables(span)
    seen = set()
    with span.path.open("rb") as stream:
        for ident, slot, reserved in routes:
            key = f"{ident:016x}"
            if key not in PROGRAMS:
                continue
            entry = objects[slot]
            offset, size = entry[2], entry[4]
            if (reserved or key in seen or entry[0] != ident or entry[6] != 2 or
                    not 0 < size <= index.MAX_PAYLOAD or offset + size > span.size):
                raise ValueError("Invalid paired compute route")
            stream.seek(span.offset + offset)
            library = stream.read(size)
            if len(library) != size or index.sha(library) != entry[-1]:
                raise ValueError("Invalid paired compute library")
            seen.add(key)
            yield key, library
    if seen != PROGRAMS:
        raise ValueError("Missing paired compute route")


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64" and
                     int(platform.mac_ver()[0].split(".")[0]) >= 26, "requires Apple Silicon and macOS 26")
class EmbeddedMetal(unittest.TestCase):
    def test_vm_read_boundaries(self):
        with tempfile.TemporaryDirectory(prefix="g3-compute-vm-") as folder:
            binary = Path(folder) / "compute-vm"
            subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-target", "arm64-apple-macos26.0",
                            "-DGOW3_HOST_COMPONENT_TEST=1", "-DGOW3_IOS=1", "-DG3_COMPUTE_VM_TEST=1",
                            "-O2", "-fblocks", "-I", ROOT, "-I", ROOT / "src",
                            ROOT / "tests/mac_compute_memory.c", "-Wl,-dead_strip", "-o", binary], check=True)
            subprocess.run([binary], cwd=folder, check=True, timeout=30)

    def test_native_dispatch(self):
        with tempfile.TemporaryDirectory(prefix="g3-embedded-") as folder:
            tests = ROOT / "tests"
            binary = Path(folder) / "embedded"
            for sdk, target in (("iphoneos", "arm64-apple-ios26.0"), ("macosx", "arm64-apple-macos26.0")):
                memory = Path(folder) / (sdk + ".o")
                clang = ["xcrun", "--sdk", sdk, "clang", "-target", target, "-O2", "-fblocks",
                         "-fmodules-cache-path=" + str(Path(folder) / sdk),
                         "-I", ROOT, "-I", ROOT / "src", "-I", IOS]
                subprocess.run([*clang, "-DGOW3_HOST_COMPONENT_TEST=1", "-DGOW3_IOS=1", "-c",
                                tests / "mac_compute_memory.c", "-o", memory], check=True)
                args = ["-fobjc-arc", tests / "mac_embedded_compute.m"]
                if sdk == "iphoneos":
                    subprocess.run([*clang, *args, "-fsyntax-only"], check=True)
                else:
                    subprocess.run([*clang, *args, memory, "-framework", "Metal", "-framework", "Foundation",
                                    "-Wl,-dead_strip", "-o", binary], check=True)
            inputs = [os.environ.get(k) for k in ("G3_COMPUTE_IMAGE", "G3_COMPUTE_PAIR", "G3_COMPUTE_TOUCHNX")]
            if not any(inputs):
                self.skipTest("set G3_COMPUTE_IMAGE, G3_COMPUTE_PAIR and G3_COMPUTE_TOUCHNX for paired Metal libraries")
            self.assertTrue(all(inputs), "incomplete graphics pair")
            for key, data in paired_compute(*map(Path, inputs)):
                with self.subTest(program=key):
                    run = subprocess.run([binary, key], input=data, capture_output=True, cwd=folder,
                                         env=dict(os.environ, MTL_DEBUG_LAYER="1"), timeout=60)
                    self.assertEqual(run.returncode, 0, run.stderr.decode(errors="replace")[-1500:])
                    expected = ("comparisons=1 bytes=524288 stale=1 upload=278528/278528 calls=2/2"
                                if key == "40e31a6e952b7ec1" else
                                "comparisons=8 bytes=4194304 stale=1 upload=2304/1792 calls=24/8")
                    self.assertEqual(run.stdout.decode().strip(), "Metal 4 " + expected)
                    print(key, expected)


if __name__ == "__main__":
    unittest.main()

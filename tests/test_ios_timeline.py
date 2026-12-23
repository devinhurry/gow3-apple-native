"""Exercise the iOS replay timeline with a real Apple Silicon Metal 4 queue.

The test shader is compiled offline into a temporary metallib. No game data or
runtime shader conversion is involved. An iPhone SDK syntax check is separate
from the Mac execution; it is not a substitute for an iOS device test.
"""
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / "packaging/ios"
SOURCE = ROOT / "tests/ios_timeline.m"
SOURCES = [SOURCE, IOS / "Timeline.m", IOS / "MetalReplay.m"]
SHADER = r"""
#include <metal_stdlib>
using namespace metal;
kernel void timeline_copy(const device uint *src [[buffer(0)]],
                          device uint *dst [[buffer(1)]],
                          uint i [[thread_position_in_grid]]) {
    dst[i] = src[i];
}
"""


@unittest.skipUnless(sys.platform == "darwin", "Apple toolchain required")
class IosTimeline(unittest.TestCase):
    def test_iphone_sdk_syntax(self):
        subprocess.run([
            "xcrun", "--sdk", "iphoneos", "clang", "-arch", "arm64",
            "-miphoneos-version-min=26.0", "-fobjc-arc", "-fblocks",
            "-Wall", "-Wextra", "-Werror", "-I", IOS, "-fsyntax-only",
            *SOURCES,
        ], check=True, timeout=60)

    @unittest.skipUnless(platform.machine() == "arm64", "native Apple Silicon required")
    def test_real_metal4_queue(self):
        with tempfile.TemporaryDirectory(prefix="g3-timeline-") as tmp:
            tmp = Path(tmp)
            shader, air = tmp / "copy.metal", tmp / "copy.air"
            library, binary = tmp / "copy.metallib", tmp / "timeline"
            shader.write_text(SHADER)
            subprocess.run([
                "xcrun", "--sdk", "macosx", "metal", "-c", shader, "-o", air,
            ], check=True, timeout=60)
            subprocess.run([
                "xcrun", "--sdk", "macosx", "metallib", air, "-o", library,
            ], check=True, timeout=60)
            subprocess.run([
                "xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks",
                "-Wall", "-Wextra", "-Werror", "-I", IOS, *SOURCES,
                "-framework", "Foundation", "-framework", "Metal", "-o", binary,
            ], check=True, timeout=60)
            result = subprocess.run([binary, library], text=True, capture_output=True, timeout=45)
            if result.returncode == 77:
                self.skipTest(result.stderr.strip() or "Metal 4 device unavailable")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS: Metal 4 timeline and replay", result.stdout)
            print(result.stdout, end="")
            if result.stderr:
                print(result.stderr, end="", file=sys.stderr)


if __name__ == "__main__":
    unittest.main()

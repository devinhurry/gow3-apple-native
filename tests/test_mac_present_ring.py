"""Test the real Metal 4 presentation ring with independent GPU queues."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64",
                     "native Apple Silicon is required")
class MacPresentRing(unittest.TestCase):
    def test_gated_reuse(self):
        with tempfile.TemporaryDirectory(prefix="g3-present-ring-") as tmp:
            binary = Path(tmp) / "present-ring"
            subprocess.run([
                "xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks",
                "-Wall", "-Wextra", "-Werror", "-DG3_MOBILE_TEST", "-I", ROOT / "packaging/ios",
                ROOT / "tests/metal4_present_ring.m", ROOT / "packaging/ios/MobileLifecycle.c",
                ROOT / "packaging/ios/MobileLog.c", "-framework", "Foundation",
                "-framework", "Metal", "-o", binary,
            ], check=True, timeout=60)
            result = subprocess.run([binary], text=True, capture_output=True, timeout=30,
                                    env=dict(os.environ, MTL_DEBUG_LAYER="1"))
            if result.returncode == 77:
                self.skipTest(result.stderr.strip())
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS: Metal 4 presentation ring", result.stdout)
            self.assertIn("queue/command/event/allocator/texture failures are typed and atomic", result.stdout)
            self.assertIn("PASS: independent temporal and raw reads", result.stdout)
            print(result.stdout, end="")


if __name__ == "__main__":
    unittest.main()

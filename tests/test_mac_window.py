"""Exercise the Mac Metal guest-address resolver without a game image."""
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64",
                     "native Apple Silicon required")
class MacMetalWindow(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="g3-mac-window-")
        cls.binary = Path(cls.tmp.name) / "window"
        subprocess.run([
            "xcrun", "--sdk", "macosx", "clang", "-arch", "arm64", "-std=gnu11",
            "-DGOW3_HOST_COMPONENT_TEST=1", "-DGOW3_IOS=1", "-fblocks", "-Wall", "-Wextra",
            "-Wno-unused-function", "-I", ROOT, "-I", ROOT / "src",
            ROOT / "tests/test_mac_window.c", "-Wl,-dead_strip", "-o", cls.binary,
        ], check=True, timeout=60)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def check_case(self, name):
        result = subprocess.run([self.binary, name], text=True, capture_output=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"PASS: Mac Metal window {name}", result.stdout)

    def test_ranges_aliases_and_crossings(self):
        self.check_case("basic")

    def test_generation_protection_and_unmap(self):
        self.check_case("generation")

    def test_backing_lifetimes(self):
        self.check_case("lifetime")

    def test_real_mapping_alias_remap_and_protection(self):
        self.check_case("real")

    def test_concurrent_remapping(self):
        self.check_case("concurrency")


if __name__ == "__main__":
    unittest.main()

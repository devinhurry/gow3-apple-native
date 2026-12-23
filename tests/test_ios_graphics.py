"""Test the Darwin event ABI and mobile texture decoding without a game image."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class MobileGraphics(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "darwin", "Apple kqueue required")
    def test_graphics(self):
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as tmp:
            check = Path(tmp) / "graphics"
            subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-Wall", "-Wextra", "-Werror",
                            "-I", root, "-I", root / "src", root / "tests/ios_graphics.c", "-o", check], check=True)
            subprocess.run([check], check=True, cwd=tmp)


if __name__ == "__main__":
    unittest.main()

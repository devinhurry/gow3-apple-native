"""Portable game-slot ordering fixture (no graphics device or game needed)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class VideoOutOrder(unittest.TestCase):
    def test_game_slot_ledger(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "videoout-order"
            src = Path(__file__).resolve().with_name("videoout_order.c")
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall",
                            "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

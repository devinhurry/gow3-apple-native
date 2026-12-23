# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TESTS = Path(__file__).resolve().parent


@unittest.skipUnless(sys.platform == "darwin", "Darwin thread and clock primitives")
class MobileLifecycle(unittest.TestCase):
    def test_pause_resume_and_persistent_logs(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            executable = work / "check"
            ios = TESTS.parent / "packaging/ios"
            subprocess.run(["cc", "-std=gnu11", "-DG3_MOBILE_TEST", "-Wall", "-Wextra", "-Werror",
                            TESTS / "ios_lifecycle.c", ios / "MobileLifecycle.c",
                            ios / "MobileLog.c", "-o", executable], check=True)
            doc = work / "Documents"
            doc.mkdir()
            log = doc / "log.txt"
            log.write_text("last session marker\n")
            subprocess.run([executable, doc], check=True, timeout=10)
            entries = log.read_text()
            self.assertEqual((doc / "log.prev.txt").read_text(), "last session marker\n")
            self.assertEqual(entries.count("first-presented-frame"), 2)
            self.assertEqual(entries.count("metal-drained"), 2)
            self.assertIn("sanitized line line line line\n", entries)
            subprocess.run([executable, doc], check=True, timeout=10)
            self.assertEqual((doc / "log.prev.txt").read_text(), entries)
            rollover = work / "rollover"
            rollover.mkdir()
            subprocess.run([executable, rollover], check=True, timeout=10)
            files = [rollover / n for n in ("log.txt", "log.prev.txt")]
            self.assertTrue(all(0 < p.stat().st_size <= 256 * 1024 for p in files))
            self.assertIn("last-entry", files[0].read_text())

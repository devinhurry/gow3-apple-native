# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest


TESTS = Path(__file__).resolve().parent


@unittest.skipUnless(sys.platform == "darwin", "Darwin stdio streams")
class MobileRunLog(unittest.TestCase):
    def test_app_installs_one_best_effort_uncaught_exception_handler(self):
        app = (TESTS.parent / "packaging/ios/App.m").read_text()
        handler = app.split("static void g3UncaughtException", 1)[1].split("}", 1)[0]
        main = app.split("int main(", 1)[1]
        self.assertEqual(app.count("NSSetUncaughtExceptionHandler("), 1)
        self.assertEqual(app.count("NSGetUncaughtExceptionHandler("), 1)
        order = [main.index(token) for token in (
            "g3_mobile_log_start(", "g3PreviousExceptionHandler=NSGetUncaughtExceptionHandler()",
            "NSSetUncaughtExceptionHandler(g3UncaughtException)", "UIApplicationMain(")]
        self.assertEqual(order, sorted(order))
        self.assertIn("g3_mobile_log_uncaught_objc();", handler)
        self.assertIn("if (g3PreviousExceptionHandler) g3PreviousExceptionHandler(exception);", handler)
        self.assertNotIn("g3_mobile_log_flush(", handler)
        self.assertNotIn("g3_mobile_log(", handler)

    def test_console_order_privacy_hang_fatal_and_rotation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            ios = TESTS.parent / "packaging/ios"
            binary = root / "console"
            subprocess.run(["cc", "-std=gnu11", "-DG3_MOBILE_TEST", "-Wall", "-Wextra", "-Werror",
                            "-I", ios, TESTS / "ios_mobile_log.c", ios / "MobileLog.c", ios / "RenderDiagnostic.c", "-o", binary], check=True)
            docs = root / "Documents"
            docs.mkdir()
            active = docs / "log.txt"
            previous = docs / "log.prev.txt"
            active.write_text("old session\n")
            started = subprocess.run([binary, docs, "startup"], capture_output=True, timeout=10)
            self.assertEqual(started.returncode, 0, started.stderr)
            self.assertIn(b"system-crash-channel\n", started.stderr)
            first = active.read_text()
            self.assertEqual(first.count("fatal-objc-uncaught see-system-crash-report"), 1)
            self.assertEqual(previous.read_text(), "old session\n")
            ordered = ("launch fixture", "stdout video-out targets=3 width=1280 height=720",
                       "stderr gnm-unsupported opcode=0x50 packetOffset=16", "guest-stop reason=GNM WAIT_REG_MEM",
                       "boot complete")
            self.assertEqual(sorted(first.index(part) for part in ordered), [first.index(part) for part in ordered])
            self.assertEqual(first.count("gnm-invalid-command-count"), 16)
            self.assertEqual(first.count("gnm-worker-stop reason="), 1)
            self.assertIn("gnm-worker-stop reason=unclassified", first)
            self.assertIn("guest-unresolved-import slot=72", first)
            self.assertIn("guest-module-start module=2 nativeBindings=17", first)
            self.assertNotIn("12345", first)
            for sensitive in ("/private", "secret", "not-for-log", "GNM submit"):
                self.assertNotIn(sensitive, first)
            with subprocess.Popen([binary, docs, "blocked"]) as blocked:
                try:
                    expiry = time.monotonic() + 3
                    while time.monotonic() < expiry and "gpu-drain waiting" not in active.read_text():
                        time.sleep(0.01)
                    live = active.read_text()
                    self.assertIn("gnm-worker-stop reason=GNM WAIT_REG_MEM", live)
                    self.assertIn("gpu-drain waiting", live)
                    self.assertEqual(previous.read_text(), first)
                finally:
                    blocked.terminate()
            failed = subprocess.run([binary, docs, "fatal"], capture_output=True, timeout=10)
            self.assertEqual(failed.returncode, -signal.SIGABRT, failed.stderr)
            last = active.read_text()
            self.assertEqual(previous.read_text(), live)
            self.assertIn("guest-debug-exception code=0x5", last)
            self.assertIn("gnm-worker-stop reason=GNM SET_PREDICATION", last)
            self.assertIn("host-fatal fixture", last)
            self.assertNotIn("eebbee", last)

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

    def test_app_logs_the_classified_game_report_before_presenting_it(self):
        app = (TESTS.parent / "packaging/ios/App.m").read_text()
        callback = app.split("- (void)reportGameStop:", 1)[1].split("\n}", 1)[0]
        self.assertLess(callback.index("g3_mobile_log_game_alert("), callback.index("[self error:"))
        self.assertIn("alert.reason,alert.shader", callback)
        self.assertEqual(app.count("g3_mobile_log_game_alert("), 1)
        panel = (TESTS.parent / "packaging/ios/ErrorPanel.h").read_text()
        self.assertNotIn("g3_mobile_log_game_alert(", panel)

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
            with subprocess.Popen([binary, docs, "indexed-alert"]) as blocked:
                try:
                    expiry = time.monotonic() + 3
                    alert = "game-alert stage=game-runtime reason=Metal 4 indexed triangles recoverable=0"
                    expected = [
                        alert,
                        "fragment: 3ea8243dc299f63d (layout-rejected)",
                        "indexed-bind: variant=0 op=texture-type binding=4 expected=3 actual=2",
                        "location=Geometry.inc:404 stage=fragment vs=3ea8243d8634f5c0 ps=3ea8243dc299f63d",
                    ]
                    while time.monotonic() < expiry:
                        alert_log = active.read_text()
                        rows = [line for line in alert_log.splitlines() if "game-alert " in line]
                        if rows:
                            break
                        time.sleep(0.01)
                    self.assertEqual(len(rows), 1, alert_log)
                    self.assertIsNone(blocked.poll())
                    for part in expected:
                        self.assertIn(part, rows[0])
                    self.assertLess(alert_log.index("guest-stop reason=Metal 4 indexed triangles"),
                                    alert_log.index(alert))
                    self.assertNotIn("/private/", alert_log)
                finally:
                    blocked.terminate()
            with subprocess.Popen([binary, docs, "indexed-depth-alert"]) as blocked:
                try:
                    deadline = time.monotonic() + 3
                    detail = "indexed-depth: reason=color-depth-samples draw=960x540"
                    depth_alert_log = ""
                    while time.monotonic() < deadline:
                        depth_alert_log = active.read_text()
                        if detail in depth_alert_log:
                            break
                        time.sleep(0.01)
                    self.assertIsNone(blocked.poll())
                    self.assertIn(detail, depth_alert_log)
                    self.assertIn("depth=960x540/2x format=260 color=960x540/1x format=80 owner=valid", depth_alert_log)
                    self.assertNotIn("/private/", depth_alert_log)
                    self.assertEqual(previous.read_text(), alert_log)
                finally:
                    blocked.terminate()
            unknown = subprocess.run([binary, docs, "unknown-alert"], capture_output=True, timeout=10)
            self.assertEqual(unknown.returncode, 0, unknown.stderr)
            unknown_log = active.read_text()
            self.assertIn("game-alert stage=game-runtime reason=Metal 4 fullscreen pass recoverable=1", unknown_log)
            self.assertIn("layout-rejected; reflection-layout-rejected", unknown_log)
            self.assertIn("fragment: 00000000000000ff (unclassified)", unknown_log)
            self.assertIn("game-alert stage=game-runtime reason=unclassified recoverable=0", unknown_log)
            self.assertNotIn("/private/", unknown_log)
            self.assertEqual(previous.read_text(), depth_alert_log)
            failed = subprocess.run([binary, docs, "fatal"], capture_output=True, timeout=10)
            self.assertEqual(failed.returncode, -signal.SIGABRT, failed.stderr)
            last = active.read_text()
            self.assertEqual(previous.read_text(), unknown_log)
            self.assertIn("guest-debug-exception code=0x5", last)
            self.assertIn("gnm-worker-stop reason=GNM SET_PREDICATION", last)
            self.assertIn("host-fatal fixture", last)
            self.assertNotIn("eebbee", last)

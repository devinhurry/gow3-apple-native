"""Test asynchronous stop against the real Darwin guest event queue."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "tests/ios_event_stop.c"


@unittest.skipUnless(sys.platform == "darwin", "Darwin kqueue and Apple clang required")
class IosEventStop(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="g3-event-stop-")
        tmp = Path(cls.tmp.name)
        (tmp / "cpu").mkdir()
        # Only the unrelated module-loading declarations from trace.h are
        # needed to compile Bootstrap.c for this isolated component test.
        (tmp / "cpu/trace.h").write_text(
            "#pragma once\n#include <stdint.h>\nextern int bbcpu_recomp_count;\n"
            "void (*bbcpu_recomp_at(uint64_t))(void);\n")
        cls.binary = tmp / "event-stop"
        cls.flags = ["-std=gnu11", "-fblocks", "-Wall", "-Wextra", "-Werror",
                     "-I", ROOT, "-I", ROOT / "src", "-I", tmp]
        subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                        *cls.flags, SOURCE, "-Wl,-dead_strip", "-o", cls.binary],
                       check=True, timeout=60)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_case(self, name):
        result = subprocess.run([self.binary, name], text=True, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"PASS: event stop {name}", result.stdout)

    def test_normal_guest_events(self):
        self.run_case("normal")

    def test_stop_before_wait(self):
        self.run_case("before")

    def test_stop_between_registration_and_kernel_wait(self):
        self.run_case("transition")

    def test_stop_after_queue_deletion(self):
        self.run_case("delete")

    def test_stop_if_trigger_fails(self):
        self.run_case("failwake")

    def test_stop_wakes_waiters_on_multiple_queues(self):
        self.run_case("blocked")

    def test_main_guest_unwinds_after_cleanup(self):
        self.run_case("main")


if __name__ == "__main__":
    unittest.main()

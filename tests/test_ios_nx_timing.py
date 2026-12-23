from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TESTS=Path(__file__).resolve().parent

@unittest.skipUnless(sys.platform=="darwin","Darwin counters and stdio")
class NxTiming(unittest.TestCase):
    def test_upstream_windows_through_device_log_sink(self):
        ios=TESTS.parent/"packaging/ios"
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp); binary=p/"summary"
            subprocess.run(["cc","-std=gnu11","-DG3_MOBILE_TEST","-DG3_NX_TIMING_TEST",
                            "-Wall","-Wextra","-Werror","-I",ios,TESTS/"ios_nx_timing.c",
                            ios/"NxTiming.c",ios/"MobileLog.c","-o",binary],check=True)
            subprocess.run([binary,p],check=True)
            log=(p/"log.txt").read_text()
            self.assertEqual(log.count("[nvn] timing up to frame"),3)
            self.assertIn("frame interval up to frame 300: >16.7ms 299 / 299 frames, p99 20.00 ms",log)
            self.assertIn("frame interval up to frame 600: >33.3ms 300 / 300 frames, p99 100.00 ms",log)
            self.assertIn("frame interval up to frame 900: >33.3ms 0 / 299 frames, p99 16.00 ms",log)
            self.assertEqual(log.count("archive lookups found 3 / 2.0 ms, found none 2 / 4.0 ms"),1)
            self.assertEqual(log.count("built 1 (0.0 ms looking up, 13.0 ms building)"),1)
            self.assertEqual(log.count("present command buffer GPU time over 600 presents"),1)
            self.assertIn("through the bilinear pass: p50 2.000 ms, p95 2.000 ms, max 2.000 ms",log)
            self.assertNotIn("NVN submit+present",log) # no corresponding PS4 measure
            self.assertNotIn("top yielders",log)

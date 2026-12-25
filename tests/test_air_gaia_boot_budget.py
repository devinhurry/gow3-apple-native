import unittest
import tempfile
from pathlib import Path
from air_gaia_boot_budget import READY,budget,install


class GaiaBootBudget(unittest.TestCase):
    def test_real_ready_gets_separate_bounded_gameplay_budget(self):
        self.assertEqual(budget(0,199,None),("startup",11))
        self.assertEqual(budget(0,199,199),("gameplay",240))
        self.assertEqual(budget(0,439,199),("gameplay-timeout",0))
        self.assertEqual(budget(0,211,None),("startup-timeout",0))
        self.assertEqual(budget(0,220,220),("startup-timeout",0))
        self.assertEqual(budget(0,449,210),("gameplay",1))
        self.assertEqual(budget(0,450,210),("gameplay-timeout",0))

    def test_marker_is_real_host_ready_line_not_gpu_metadata(self):
        self.assertTrue(READY.search(b"2026-12-25 14:04:49.609 capture43-signed[31798:55374514] Mac Metal 4 ready on Apple M2, split threshold 64"))
        self.assertFalse(READY.search(b"fake Metal 4 ready"))
        self.assertFalse(READY.search(b"Host frame 1620: rendered 59.93 FPS"))


    def test_auto_receipt_needs_typed_capture_not_an_action_file(self):
        with tempfile.TemporaryDirectory() as d:
            b,o=Path(d)/"runner.py",Path(d)/"out.py"
            b.write_text('import argparse\nUNSIGNED="'+64*'a'+'"\nSIGNED="'+64*'b'+'"\n'
                         'try:code=subprocess.run([a.executable,a.rom,a.graphics,pair,a.bundle,user],env=env,cwd=a.out,\n'
                         '  timeout=240)\nexcept:pass\n'
                         'fit=(a.out/".gaia-action-3.json").is_file()\n')
            install(b,o,'c'*64,'d'*64,automatic=True)
            a=o.read_text()
            self.assertNotIn(".gaia-action-3.json",a)
            self.assertIn("feet-pixels candidate_bound_frame=",a)
            self.assertIn("wait_ready_then_gameplay(",a)
            compile(a,str(o),"exec")

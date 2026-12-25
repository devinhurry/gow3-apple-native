import unittest
from air_gaia_boot_budget import READY,budget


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

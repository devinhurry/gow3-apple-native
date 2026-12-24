# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from mac_battle import run_failure

class DepthTermination(unittest.TestCase):
    def test_waits_only_for_known_preliminaries(self):
        geometry="GNM geometry check Geometry.inc:900 vs=16e114da5547ec23 ps=16e114da9da4908f count=126 width=1280"
        null="2026-12-25 03:23:36.778 play-test[10000:34091336] Metal 4 draw failed: (null)"
        for line in (geometry,null):
            self.assertTrue(run_failure(line,False))
            self.assertFalse(run_failure(line,True))
        for line in ("GNM worker stopped: Metal 4 indexed triangles",
                     geometry.replace("count=126","count=127"),"FATAL unrelated error",
                     "Metal 4 queue failed: timed out"):
            self.assertTrue(run_failure(line,True))
        self.assertFalse(run_failure("registry-first writer=1 overlap=2",True))

if __name__=="__main__": unittest.main()

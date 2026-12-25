# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from shadow_route_receipt import summarize

class Routes(unittest.TestCase):
    def test_fetch_is_not_receiver(self):
        d=summarize(["Metal 4 fetch 3af97853d381d0b6_0 attributes=1",
                     "feet-scout frame=3920 closed=1 roster_complete=0 coverage=unknown"],3131)
        self.assertEqual((d["qualified"],d["fetches"],d["observed_offset"]), (0,1,789))
        self.assertEqual(d["suggested_inspection_only"],3949)
    def test_reject_similar_text_and_ambiguous_close(self):
        marker="feet-scout frame=3920 closed=1 roster_complete=0 coverage=unknown"
        self.assertEqual(summarize(["another shader with cohort=historical-packet-shape-only"],3131)["qualified"],0)
        with self.assertRaises(ValueError): summarize([marker,marker],3131)
        with self.assertRaises(ValueError): summarize([marker],None)

if __name__=="__main__": unittest.main()

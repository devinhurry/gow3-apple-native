# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from shadow_effect_receipt import inspect

E = "feet-effect "
A = "id=1 kind=bookkeeping frame=3905 order=1532 pass=12 role=indexed-primary match=3 load=1 store=1 map_known=1 generation=2 last_submit=15115 epoch_known=0 epoch=0 completeness=unknown"
R = "id=2 kind=resolve frame=3905 order=1960 load=1 store=3 generation=2 last_submit=15115 completeness=unknown"
B = "id=3 kind=binding frame=3905 order=1995 resolve_event=2 typed=1 slot=3 map_known=1 generation=2 last_submit=15115 completeness=unknown"


class ShadowEffectReceipt(unittest.TestCase):
    def call(self, *rows):
        return inspect(E + r for r in rows)

    def test_valid_join_still_never_proves_coverage(self):
        self.assertEqual(self.call(A,R,B), "typed-resolve-bound-only")

    def test_same_submission_later_effect_is_not_same_written_contents(self):
        later = A.replace("id=1", "id=3").replace("order=1532", "order=1980")
        self.assertEqual(self.call(A,R,later,B.replace("id=3", "id=4")), "rejected")

    def test_stale_and_conflicting_views(self):
        self.assertEqual(self.call(A,R,B.replace("frame=3905", "frame=3906")), "rejected")
        self.assertEqual(self.call(A,R,B.replace("generation=2", "generation=4")), "rejected")

    def test_missing_ambiguous_truncated_or_untyped_fails_closed(self):
        for rows in ((A,B),(A,R,B,"truncated=1 completeness=unknown"),
                     (A,R,B,"malformed"), (A,R,B,B.replace("id=3","id=4")), (A,R,B.replace("typed=1","typed=0"))):
            self.assertEqual(self.call(*rows), "unknown")

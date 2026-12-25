# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

def classify_draw(row):
    if (not row["pass"] or row["load"]!="load" or row["store"]!="store" or
        not row["primary_owner"] or row["secondary"]):
        return "unproven-writer"
    reasons=row["reject"]
    if reasons==0: return "same-state-min"
    if reasons==0x200 and row["control"]==0x2002b9: return "alternate-stencil-min"
    return "incompatible-or-unknown"

class Writer(unittest.TestCase):
    def test_partial_match_does_not_excuse_write(self):
        base=dict(pass_=1,load="load",store="store",primary_owner=True,secondary=False,reject=0,control=0x4004b9)
        base["pass"]=base.pop("pass_")
        self.assertEqual(classify_draw(base),"same-state-min")
        self.assertEqual(classify_draw(dict(base,reject=0x200,control=0x2002b9)),"alternate-stencil-min")
        self.assertEqual(classify_draw(dict(base,reject=0x220,control=0x2002b9)),"incompatible-or-unknown")
        for changed in ({"pass":0},{"load":"clear"},{"store":"resolve"},{"primary_owner":False},{"secondary":True}):
            self.assertEqual(classify_draw(dict(base,**changed)),"unproven-writer")

if __name__=="__main__": unittest.main()

# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from dataclasses import replace
from shadow_roi_ordered_samples import Packet, View, reduce_roi, read_metadata_scout

class Contract(unittest.TestCase):
    a,b,c=(3920,7,5),(3920,7,6),(3920,8,1)
    target=(12,4)
    view=View(91,17,8,9,10,1,"2D","BGRA8")
    def packet(self,key,mask):
        return Packet(key,self.target,self.view,True,True,mask)
    def reduce(self, keys, rows, complete=True, truncated=False):
        return reduce_roi(keys,rows,4,self.view,self.target,complete=complete,truncated=truncated)
    def test_complementary_samples_and_late_overwrite(self):
        a,b,c=self.a,self.b,self.c
        p,q=self.packet(a,b"WWCC"),self.packet(b,b"CCWW")
        self.assertEqual(self.reduce([a,b],{a:p,b:q}),b"1111")
        for v in (replace(self.view,write=11),replace(self.view,content=10),
                  replace(self.view,mapping=9),replace(self.view,parent=18)):
            r=replace(self.packet(c,b"CWCC"),view=v)
            self.assertEqual(self.reduce([a,b,c],{a:p,b:q,c:r}),b"1011")
    def test_missing_unverified_or_wrong_generation_is_unknown(self):
        a,b,c=self.a,self.b,self.c
        p=self.packet(a,b"WWCC")
        for missing in (None,replace(self.packet(b,b"CCWW"),target_generation=(12,5))):
            rows={a:p,c:self.packet(c,b"WCUC")}
            if missing is not None: rows[b]=missing
            self.assertEqual(self.reduce([a,b,c],rows),b"1???")
        for k in ("readonly_depth_owner","baseline_equal","view"):
            p=replace(self.packet(a,b"WCUW"),**{k:None})
            self.assertEqual(self.reduce([a],{a:p}),b"?0??")
    def test_metadata_never_complete_and_validates_cap(self):
        metadata=[f"feet-census seq={i} kind=geometry frame=3920 coverage=unknown baseline=unknown"
                  for i in range(1,193)]
        close="feet-census truncated=1 coverage=unknown baseline=unknown"
        self.assertEqual(read_metadata_scout(metadata+[close]),
                         dict(records=192,truncated=True,complete=False))
        self.assertFalse(read_metadata_scout(metadata[:1])["complete"])
        relative=[s.replace("3920",str(3925+i)) for i,s in enumerate(metadata[:2])]
        self.assertEqual(read_metadata_scout(relative,center=3949,radius=24)["records"],2)
        for invalid in ([relative[0].replace("3925","3924")],
                        [relative[0],relative[1].replace("3926","3924")]):
            with self.assertRaises(ValueError):
                read_metadata_scout(invalid,center=3949,radius=24)
        for invalid in ([metadata[1]],metadata[:1]+[close],
                        [metadata[0].replace("coverage=unknown","coverage=all")]):
            with self.assertRaises(ValueError):
                read_metadata_scout(invalid)

    def test_completeness_and_wire_rejections(self):
        a,b=self.a,self.b
        p=self.packet(a,b"WWWW")
        self.assertEqual(self.reduce([a],{a:p},complete=False),b"????")
        self.assertEqual(self.reduce([a],{a:p},truncated=True),b"????")
        for keys,rows in (([b,a],{a:p}),([a,a],{a:p}),([a],{b:p}),
                          ([a],{a:replace(p,effects=b"W")}),
                          ([a],{a:replace(p,effects=b"WWXX")})):
            with self.assertRaises(ValueError):
                self.reduce(keys,rows)

if __name__=="__main__": unittest.main()

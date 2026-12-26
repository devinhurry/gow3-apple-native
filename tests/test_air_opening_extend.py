import os
from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"packaging/ios"))
import compact
from air_opening_extend import extend
from air_opening_route_manifest import AMBIENT,HORSE

@unittest.skipUnless(os.getenv("GOW3_TOUCHNX") and sys.platform=="darwin","needs local packer and Apple compression")
class Roundtrip(unittest.TestCase):
    def test_originals_preserved(self):
        tn=Path(os.environ["GOW3_TOUCHNX"])
        sys.path.insert(0,str(tn))
        from tools import dmromfs
        with tempfile.TemporaryDirectory() as path:
            d=Path(path)
            start={"romfs/"+HORSE:b'h'*600000,"romfs/EXEC/UNCHANGED.TXT":b'base'}
            original=start|{"romfs/"+AMBIENT:b'x'*550000}
            def image(out,files):
                Path(dmromfs.write(compact.rows(files),str(out),lambda k,f:f.write(files[k]))).rename(out)
            image(d/"raw",start);image(d/"full",original)
            compact.pack(d/"raw",d/"base",d/"work",tn)
            scene=dict(seen_dodge_tutorial=True,stock_source_verified=True,sea_horse_anchor_line=3)
            trace="\n".join([f"DIAG ROMFS lookup /{HORSE}: found",f"DIAG ROMFS read {HORSE} offset=0 result=32 logical=600000",
                    f"DIAG ROMFS lookup /{AMBIENT}: found",f"DIAG ROMFS read {AMBIENT} offset=0 result=32 logical=550000"])
            result=extend(d/"base",d/"full",trace,scene,d/"out",tn)
            self.assertEqual((result["retained"],result["additions"]),(2,1))
            import hashlib
            self.assertEqual(result["member_digests"],{k:hashlib.sha256(v).hexdigest() for k,v in original.items()})

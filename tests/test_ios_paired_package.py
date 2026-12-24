# SPDX-License-Identifier: GPL-2.0-or-later
from copy import deepcopy
import hashlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch
import zipfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"packaging/ios"))
import paired_profiles as P

PREFIX="Payload/GOW3.app/"

class PairedPackage(unittest.TestCase):
    def sample(self, change=None):
        fake={f"{row['directory']}/{name}":f"{mode}/{name}".encode()
              for mode,row in P.ROWS.items() for name in P.NAMES}
        fake["Game/Pair.plist"]=b"manifest"
        rows=deepcopy(P.ROWS)
        for row in rows.values():
            for name in P.NAMES:
                row[name]=hashlib.sha256(fake[f"{row['directory']}/{name}"]).hexdigest()
        manifest=P.MANIFEST|{"profiles":rows}
        if change: change(fake)
        buf=io.BytesIO()
        with zipfile.ZipFile(buf,"w") as z:
            for name,data in fake.items(): z.writestr(PREFIX+name,data)
        return zipfile.ZipFile(buf),manifest,rows

    def test_exact_inventory(self):
        z,m,rows=self.sample()
        with z,patch.object(P,"MANIFEST",m),patch.object(P,"ROWS",rows):
            self.assertTrue(P.verify_archive(z,PREFIX,{"internal_profiles":m},required=True))
            with self.assertRaises(ValueError): P.verify_archive(z,PREFIX,{},required=True)

    def test_missing_mixed_or_extra_assets_rejected(self):
        for edit in (lambda f:f.pop("Game540/patches.bin"),
                     lambda f:f.update({"Game540/boot-linked.bin":f["Game/boot-linked.bin"]}),
                     lambda f:f.update({"Game540/romfs.img":b"extra"})):
            z,m,rows=self.sample(edit)
            with z,patch.object(P,"MANIFEST",m),patch.object(P,"ROWS",rows),self.assertRaises(ValueError):
                P.verify_archive(z,PREFIX,{"internal_profiles":m},required=True)

    def test_app_seed_is_shared_by_both_profiles_and_must_match_signed_pins(self):
        shader_id="4"*64
        raw=("# GOW3-PSO-SEED-1\t"+shader_id+"\n").encode()
        z,m,rows=self.sample(lambda files:files.update({"Game/pso_manifest.tsv":raw}))
        spec={"version":1,"bytes":len(raw),"sha256":hashlib.sha256(raw).digest()}
        pins=dict(internal_profiles=m,shader_id=shader_id,bundled_pso=spec)
        with z,patch.object(P,"MANIFEST",m),patch.object(P,"ROWS",rows):
            self.assertTrue(P.verify_archive(z,PREFIX,pins,required=True))
            with self.assertRaisesRegex(ValueError,"Missing signed bundled"):
                P.verify_archive(z,PREFIX,{"internal_profiles":m},required=True)
            with self.assertRaisesRegex(ValueError,"differs from Pair"):
                P.verify_archive(z,PREFIX,pins|{"bundled_pso":dict(spec,sha256=bytes(32))},required=True)
        extra,m,rows=self.sample(lambda files:files.update({"Game/pso_manifest.tsv":raw,"Game540/pso_manifest.tsv":raw}))
        with extra,patch.object(P,"MANIFEST",m),patch.object(P,"ROWS",rows),self.assertRaisesRegex(ValueError,"Unexpected bundled"):
            P.verify_archive(extra,PREFIX,pins,required=True)

    def test_binary_profile_symbols_cannot_cross(self):
        names=b"_g3_720_bb_recomp_init\n_g3_540_bb_recomp_init\n_g3BoundInternalHeight\n_g3PairedProfileValid\n"
        with patch.object(P.subprocess,"check_output",return_value=names.decode()):
            P.verify_symbols("sample",True)
            with self.assertRaises(ValueError): P.verify_symbols("sample",False)
        with patch.object(P.subprocess,"check_output",return_value=(names+b"_f_f00\n").decode()):
            with self.assertRaises(ValueError): P.verify_symbols("sample",True)

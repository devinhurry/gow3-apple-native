import importlib.util
from collections import Counter
from pathlib import Path
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location("preflight",ROOT/"packaging/ios/internal_profile_preflight.py")
P=importlib.util.module_from_spec(spec)
spec.loader.exec_module(P)
XML=ROOT/"patches/God_of_War_III_Remastered.xml"

class InternalProfile(unittest.TestCase):
    def test_authored_full_half_and_retained_arena(self):
        node=next(x for x in P.derive(XML).getroot().iter("Metadata") if x.get("Name")==P.CANDIDATE)
        self.assertEqual(Counter(int.from_bytes(bytes.fromhex(x.get("Value")),"little")
                                 for x in node.iter("Line")),Counter({960:5,540:7,480:1,270:1,0x90000000:1}))

    def test_unreviewed_operand_or_missing_signature_rejects(self):
        for attr,value in [("Value","abcd"),("Pattern",None)]:
            with self.subTest(attr=attr), tempfile.TemporaryDirectory() as tmp:
                tree=P.ET.parse(XML)
                node=next(x for x in tree.getroot().iter("Metadata") if x.get("Name")==P.TEMPLATE)
                line=next(node.iter("Line"))
                if value is None: del line.attrib[attr]
                else: line.set(attr,value)
                dest=Path(tmp)/"case.xml"
                tree.write(dest)
                with self.assertRaises(ValueError): P.derive(dest)

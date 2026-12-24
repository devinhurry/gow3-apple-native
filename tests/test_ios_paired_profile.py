# SPDX-License-Identifier: GPL-2.0-or-later
import importlib.util
from pathlib import Path
import unittest

IOS=Path(__file__).resolve().parents[1]/"packaging/ios"
spec=importlib.util.spec_from_file_location("namespace",IOS/"aot_namespaces.py")
N=importlib.util.module_from_spec(spec)
spec.loader.exec_module(N)

class Paired(unittest.TestCase):
    def test_symbol_classification_and_disjoint_tables(self):
        keys={"_f_00a","_d_f0","_bb_recomp_init","_rc"}
        normal=N.mapping(keys,720)
        alternate=N.mapping(keys,540)
        self.assertTrue(set(normal.values()).isdisjoint(alternate.values()))
        self.assertEqual(alternate["_rc"],"_g3_540_rc")
        for bad in ("_d_f0_BAD","_CFHost","_g3_720_rc"):
            with self.subTest(bad=bad),self.assertRaises(ValueError):
                N.mapping(keys|{bad},540)
        with self.assertRaises(ValueError): N.mapping(keys-{"_rc"},540)

    def test_boot_default_gate_and_independent_drawable_configuration(self):
        app=(IOS/"App.m").read_text()
        boot=(IOS/"Bootstrap.c").read_text()
        source=(IOS/"native.py").read_text()
        self.assertIn('if([self alternateInternalAvailable])',app)
        self.assertIn('&& [self alternateInternalAvailable] ? 540 : 720',app)
        self.assertIn('CGSizeMake(_playOutputWidth,g3PrePlayOutputHeight(_playOutputWidth))',app)
        entry=boot.split('int gow3_ios_boot(',1)[1]
        steps=[entry.index(k) for k in ('g3PairedProfileValid(bundle,screen.height)',
            'atomic_flag_test_and_set','g3BootProfileHeight=screen.height','gow3_ios_probe(')]
        self.assertEqual(steps,sorted(steps))
        self.assertIn('height == 540 ? g3_540_bb_recomp_init : g3_720_bb_recomp_init',source)
        self.assertIn('if (height != 720 && height != 540) abort();',source)

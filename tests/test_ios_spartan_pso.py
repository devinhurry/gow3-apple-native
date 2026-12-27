# SPDX-License-Identifier: GPL-2.0-or-later
from collections import Counter
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packaging/ios"))
import pso_seed
import spartan_pso as sp


def key(mask=15, blend=0, samples=1):
    data = bytearray(1592)
    for offset, value in ((180, 1), (184, 0x824a), (188, 0x07040506), (248, blend),
                          (280, mask), (312, 15), (316, 0xcc), (344, 4)):
        struct.pack_into("<I", data, offset, value)
    data[320] = data[322] = samples
    return bytes(data)


class SpartanPSO(unittest.TestCase):
    def test_checked_in_spartan_predictions(self):
        data = pso_seed.read_bounded(sp.shader_image.spartan_seed_path())
        self.assertEqual(hashlib.sha256(data).hexdigest(),
                         "acf4581443b393d8096557541ade5390f955f1c01a545185931f34d53cc9db41")
        kinds = Counter()
        for kind, row in pso_seed.iter_rows(data, pso_seed.SEED_MAGIC, sp.TARGET):
            self.assertRegex(row[0], r"^sp/[0-9]+/[0-9]+$")
            kinds[kind] += 1
        self.assertEqual(kinds, {"R": 13640, "C": 3})

    def test_reject_truncation_and_unknown_abi_before_decoding(self):
        with tempfile.TemporaryDirectory() as temp:
            p = Path(temp)/"test.spm"
            for size in (24, 3792404):
                p.write_bytes(bytes(size))
                with self.assertRaisesRegex(ValueError, "SPSM"):
                    sp.capture(p)

    def test_bgra_masks_separate_alpha_and_unsupported_state(self):
        self.assertEqual(sp.attachments(key(1))[0], [81, 0, 1, 0, 0, 1, 0, 0, 8])
        self.assertEqual(sp.attachments(key(4, 0x61000504))[0], [81, 1, 4, 5, 0, 0, 1, 0, 2])
        self.assertEqual(sp.attachments(key(7))[0][-1], 14)
        self.assertEqual(sp.blend(0x6041140d), [1, 11, 14, 0, 1, 0, 3])
        for state in (key(samples=2), key(blend=0x4000001f), key()[:64]):
            with self.assertRaises(sp.Unsupported):
                sp.attachments(state)

    def test_vertex_signature_stride_and_reserved_slots(self):
        fetch = (1, 20 << 16, 10, (13 << 15) | (7 << 12) | 0xfac)
        sig, attrs, layouts = sp.vertex_state([fetch] * 12)
        self.assertEqual(sig, bytes([0, 4, 5, 6, 7]) * 12)
        self.assertEqual(attrs[0], [30, 0, 16])
        self.assertEqual(attrs[11], [30, 0, 29])
        self.assertEqual(layouts[29], [20, 1, 1])
        self.assertEqual(layouts[25], [0, 1, 1])
        for inputs in ([fetch]*13, [(0, 0, 0, 0)]):
            with self.assertRaises(sp.Unsupported):
                sp.vertex_state(inputs)

    def test_select_unique_compatible_payload_not_first_hit(self):
        module = sp.Module(42, "vertex", 16, 0, 0, ())
        r = sp.Resolver.__new__(sp.Resolver)
        r.layouts = {}
        r.routes = {42: [0, 1, 2]}
        r.objects = [(0, 0, 0, 0, 0, 16, 1, bytes([n])*32) for n in (1, 2, 2)]
        r.vertex = {0: b"a", 1: b"b", 2: b"b"}
        self.assertEqual(r.function(module, b"b"), [3, "02"*32])
        with self.assertRaisesRegex(sp.Unsupported, "unmatched"):
            r.function(module, b"c")
        r.vertex[0] = b"b"
        with self.assertRaisesRegex(sp.Unsupported, "ambiguous"):
            r.function(module, b"b")

    def test_source_weighted_rejections_and_descriptor_dedup(self):
        banks = ({"c": "compute", "d": "compute"}, {}, {})
        a, b = (["C", [0, name]] for name in ("c", "d"))
        rows = {pso_seed.canonical("C", d): ("C", ["label", d, "C"]) for d in (a, b)}
        counts = Counter(dict(zip(rows, (3, 2))))
        base = pso_seed.encode([pso_seed.canonical("C", ["capture", a, "C"])], sp.TARGET)
        with patch.object(sp.shader_image, "repository_seed", return_value=base):
            data, result = sp.finish(rows, counts, Counter({"skipped": 1}), ["ok", "rejected"], banks,
                                     [list(rows.values())])
        self.assertEqual(result["source_rows"], 6)
        self.assertEqual(result["duplicates"], 2)
        self.assertEqual(result["already_captured"], 1)
        self.assertEqual(result["compile_rejected_source_rows"], 2)
        self.assertEqual(result["new"], 0)
        self.assertEqual((result["observed_exact"], result["observed_unique"]), (1, 2))
        self.assertEqual(len(pso_seed.parse(data, pso_seed.SEED_MAGIC, sp.TARGET, banks)), 1)


if __name__ == "__main__":
    unittest.main()

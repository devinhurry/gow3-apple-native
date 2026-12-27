# SPDX-License-Identifier: GPL-2.0-or-later
from copy import deepcopy
import hashlib
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packaging/ios"))
import pso_seed
import shader_image
import update_pso_manifest as updater

SID = "1"*64
BANKS = ({"v": "vertex", "f": "fragment", "c": "compute"}, {})
R = ["opaque-render-key", [[0, "v"], [0, "f"], [1,0,0,1,1,3,0,0,0,0,0,0], [[0]*9]*8, [], []]]
C = ["opaque-compute-key", ["C", [0, "c"]], "C"]


def capture(*rows, sid=SID):
    return ("\n".join([pso_seed.CAPTURE_MAGIC + "\t" + sid,
                       *(pso_seed.canonical(k, row) for k, row in rows)])+"\n").encode()


class PsoSeed(unittest.TestCase):
    def test_large_envelope_and_stage_bound_immutable_prebake(self):
        key = "a"*64
        row = ["kernel", ["C", [3, key]], "C"]
        banks = (*BANKS, {key: "compute"})
        data = capture(("C", row))
        self.assertEqual(pso_seed.parse(data, pso_seed.CAPTURE_MAGIC, SID, banks), [("C", row)])
        for exports in (BANKS, (*BANKS, {}), (*BANKS, {key: "fragment"})):
            with self.assertRaises(ValueError):
                pso_seed.parse(data, pso_seed.CAPTURE_MAGIC, SID, exports)
        with self.assertRaises(ValueError):
            pso_seed.parse(data.replace(key.encode(), b"A"*64), pso_seed.CAPTURE_MAGIC, SID)
        line = pso_seed.canonical("C", row)
        encoded = pso_seed.encode([line]*16341, SID)
        self.assertEqual(len(pso_seed.parse(encoded, pso_seed.SEED_MAGIC, SID, banks)), 16341)
        with self.assertRaisesRegex(ValueError, "row limit"):
            pso_seed.encode([line]*(pso_seed.MAX_ROWS+1), SID)

    def test_merge_uses_full_descriptor_and_keeps_first_label(self):
        variant = deepcopy(R)
        variant[1][2][0] = 2  # Same label, different sample count.
        original = [("R", R), ("C", C)]
        later = [("R", ["renamed", R[1]]), ("C", ["another", C[1], "C"]), ("R", variant)]
        self.assertEqual(pso_seed.merge_rows([original, later]),
                         [pso_seed.canonical(k, row) for k, row in original + [("R", variant)]])

    def test_image_specific_seeds_are_bound_nonempty_and_unique(self):
        manifests = sorted((shader_image.SOURCE_SEED.parent / "pso_seeds").glob("*.tsv"))
        self.assertTrue(manifests)
        for path in manifests:
            with self.subTest(image=path.stem):
                data = shader_image.repository_seed(path.stem)
                rows = pso_seed.parse(data, pso_seed.SEED_MAGIC, path.stem)
                self.assertTrue(rows)
                self.assertEqual(pso_seed.encode(pso_seed.merge_rows([rows]), path.stem), data)

    def test_repository_seed_requires_exact_identity(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp) / "pso_manifest.tsv"
            keyed = base.parent / "pso_seeds" / (SID + ".tsv")
            keyed.parent.mkdir()
            rows = [pso_seed.canonical("C", C)]
            base.write_bytes(pso_seed.encode(rows, "2"*64))
            with patch.object(shader_image, "SOURCE_SEED", base):
                keyed.write_bytes(pso_seed.encode(rows, SID))
                self.assertEqual(shader_image.repository_seed(SID), keyed.read_bytes())
                self.assertEqual(shader_image.repository_seed("2"*64), base.read_bytes())
                self.assertEqual(shader_image.repository_seed("3"*64), pso_seed.encode([], SID))
                with self.assertRaises(ValueError):
                    shader_image.repository_seed("../" + SID)
                for bad in (base.read_bytes(), pso_seed.encode([], SID), b"x" * (pso_seed.LIMIT + 1)):
                    keyed.write_bytes(bad)
                    with self.assertRaises(ValueError):
                        shader_image.repository_seed(SID)

    def test_checked_in_seed_and_strict_rows(self):
        data = shader_image.SOURCE_SEED.read_bytes()
        header = data.splitlines()[0].decode().split("\t")
        self.assertEqual(header[0], pso_seed.SEED_MAGIC)
        pso_seed.parse(data, pso_seed.SEED_MAGIC, SID if header[1] == "-" else header[1])
        self.assertEqual(pso_seed.parse(pso_seed.encode([], SID), pso_seed.SEED_MAGIC, SID, BANKS), [])
        self.assertEqual(pso_seed.parse(capture(("R", R), ("C", C)), pso_seed.CAPTURE_MAGIC, SID, BANKS),
                         [("R", R), ("C", C)])
        for data in (capture(("C", C), sid="2"*64), capture(("C", ["bad", ["C", [0, "f"]], "C"])),
                     capture(("C", ["dynamic", ["C", [2, "c"]], "C"])),
                     capture(("C", ["bool", ["C", [False, "c"]], "C"])),
                     capture(("R", R)) + b"junk\n"):
            with self.assertRaises(ValueError):
                pso_seed.parse(data, pso_seed.CAPTURE_MAGIC, SID, BANKS)

    def test_review_exact_package_for_atomic_update_and_preserve_order(self):
        with tempfile.TemporaryDirectory() as temp:
            d = Path(temp)
            image, pair, run1, run2, out, base = [d/name for name in
                ("shaders.img", "Pair.plist", "a.tsv", "b.tsv", "out.tsv", "base.tsv")]
            unrelated = pso_seed.encode([pso_seed.canonical("R", R)], "2"*64)
            base.write_bytes(unrelated)
            self.assertEqual(pso_seed.skip_unrelated_default(unrelated, SID), pso_seed.encode([], SID))
            with self.assertRaises(ValueError):
                pso_seed.skip_unrelated_default(unrelated + b"invalid\n", SID)
            image.write_bytes(b"graphics")
            pair.write_bytes(plistlib.dumps(dict(play=True, shader_id=SID,
               shader_image_sha256=hashlib.sha256(image.read_bytes()).digest())))
            run1.write_bytes(capture(("C", C), ("R", R)))
            run2.write_bytes(capture(("R", R)))
            class Span:
                size = 5
                def chunks(self):
                    return [b"guest"]
            class Resource:
                @staticmethod
                def dm_entries(path):
                    assert path == image
                    return {"graphics/guest.metallib": Span()}
            with patch.object(shader_image, "read_native", return_value=b"fixture"), \
                 patch.object(shader_image, "native_payload", return_value={"library": b"supplement"}), \
                 patch.object(shader_image, "resources", return_value=Resource()), \
                 patch.object(updater, "exports", side_effect=lambda b: BANKS[b == b"supplement"]), \
                 patch.object(shader_image, "SOURCE_SEED", base):
                with self.assertRaisesRegex(ValueError, "matching shader-image identity"):
                    updater.update(d, image, pair, base, [run1, run2])
                args = (d, image, pair, None, [run1, run2])
                self.assertEqual(updater.update(*args)["duplicates"], 1)
                self.assertFalse(out.exists())
                updater.update(*args, output=out)
                before = out.read_bytes()
                self.assertEqual(pso_seed.parse(before, pso_seed.SEED_MAGIC, SID, BANKS), [("C", C), ("R", R)])
                keyed = d / "pso_seeds" / (SID + ".tsv")
                keyed.parent.mkdir()
                keyed.write_bytes(before)
                self.assertEqual(updater.update(*args)["duplicates"], 3)
                run2.write_bytes(capture(("R", R), sid="3"*64))
                with self.assertRaises(ValueError):
                    updater.update(*args, output=out)
                self.assertEqual(out.read_bytes(), before)


if __name__ == "__main__":
    unittest.main()

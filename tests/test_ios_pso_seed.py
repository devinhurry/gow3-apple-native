# SPDX-License-Identifier: GPL-2.0-or-later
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
    def test_checked_in_empty_and_strict_rows(self):
        self.assertEqual(pso_seed.parse(shader_image.SOURCE_SEED.read_bytes(), pso_seed.SEED_MAGIC, SID, BANKS), [])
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
            image, pair, run1, run2, out = [d/name for name in ("shaders.img", "Pair.plist", "a.tsv", "b.tsv", "out.tsv")]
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
                 patch.object(updater, "exports", side_effect=lambda b: BANKS[b == b"supplement"]):
                args = (d, image, pair, shader_image.SOURCE_SEED, [run1, run2])
                self.assertEqual(updater.update(*args)["duplicates"], 1)
                self.assertFalse(out.exists())
                updater.update(*args, output=out)
                before = out.read_bytes()
                self.assertEqual(pso_seed.parse(before, pso_seed.SEED_MAGIC, SID, BANKS), [("C", C), ("R", R)])
                run2.write_bytes(capture(("R", R), sid="3"*64))
                with self.assertRaises(ValueError):
                    updater.update(*args, output=out)
                self.assertEqual(out.read_bytes(), before)


if __name__ == "__main__":
    unittest.main()

import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packaging/ios"))
from aot import optimization


class SharedAOTPolicy(unittest.TestCase):
    def test_defaults_preserve_validated_profiles(self):
        self.assertEqual(optimization("macosx", {}), ("3", "pre-unification-default"))
        self.assertEqual(optimization("iphoneos", {}), ("1", "pre-unification-default"))
        self.assertEqual(optimization("iphoneos", {}, play=True), ("3", "native-play-default"))
        self.assertEqual(optimization("macosx", {}, play=True), optimization("macosx", {}))
        self.assertEqual(optimization("iphoneos", {"G3_AOT_OPT":"1"}, play=True), ("1", "G3_AOT_OPT"))

    def test_shared_override_has_priority_and_legacy_is_scoped(self):
        for sdk in ("macosx", "iphoneos"):
            for n in "123":
                self.assertEqual(optimization(sdk, {"G3_AOT_OPT": n, "G3_MAC_AOT_OPT": "2"}), (n, "G3_AOT_OPT"))
        self.assertEqual(optimization("macosx", {"G3_MAC_AOT_OPT":"1"})[0], "1")
        self.assertEqual(optimization("iphoneos", {"G3_MAC_AOT_OPT":"3"})[0], "1")
        with self.assertRaises(ValueError):
            optimization("iphoneos", {"G3_AOT_OPT":"fast"})


if __name__ == "__main__":
    unittest.main()

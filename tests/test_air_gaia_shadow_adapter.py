import unittest
from air_gaia_shadow_adapter import patched


class NarrowGaiaDerivative(unittest.TestCase):
    def test_actual_ordinary_load_and_operator_capture_must_precede_scout(self):
        source=("static BOOL airGaiaHeadlessEnabled(void) {}\n"
                "BOOL g3ShadowScoutRelative(void) { return shadowScoutRelative; }\n"
                "    if (airCaptureFit43(image,rendered)) return;")
        code=patched(source)
        self.assertIn("airGaiaHeadlessEnabled() && g3AirCheckpointPayloadRead()",code)
        self.assertIn("if(!shadowGaiaFirst && rendered && staged)",code)
        self.assertIn("frames<=shadowGaiaFirst+48",code)
        self.assertIn("!shadowGaiaSampling && airCaptureFit43(image,rendered)",code)
        self.assertIn("historical_roi=0",code)
        self.assertIn("atomic_load(&shadowGaiaScope)",code)
        with self.assertRaises(AssertionError):
            patched(source.replace("airCaptureFit43","unrecognized"))

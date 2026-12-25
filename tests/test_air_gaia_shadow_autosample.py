import unittest
from air_gaia_shadow_autosample import geometry,host


class GaiaAutoSample(unittest.TestCase):
    def test_exact_loader_and_near_frame_typed_receipt(self):
        src=("BOOL g3ShadowScoutRelative(void) { return shadowScoutRelative; }\n"
             "    if (airCaptureFit43(image,rendered)) return;")
        code=host(src)
        self.assertIn("airGaiaHeadlessEnabled() && g3AirCheckpointPayloadRead()",code)
        self.assertIn("paired && rendered && frames>=paired && frames<=paired+3",code)
        self.assertIn("coverage=unknown visual_review_required=1",code)
        self.assertNotIn("pad.txt",code)

    def test_both_shader_roles_and_typed_resolved_slot(self):
        src=("    batch.draws++;\n#if G3_SHADOW_METADATA_SCOUT\n    if(g3ScoutActive()) {\n"
             "            g3ScoutLineage.consumer=g3ScoutStamp(stamp);")
        code=geometry(src)
        self.assertIn("draw->vs==G3_SHADOW_RECEIVER_VS && draw->ps==G3_SHADOW_RECEIVER_PS",code)
        self.assertIn("sameResolve && g3ScoutLineage.typedView && g3ScoutDynamicSlot==3",code)
        self.assertIn("g3ScoutLineage.resolveOrder<order",code)
        self.assertNotIn("roster_complete=1",code)
        with self.assertRaises(ValueError):
            geometry(src.replace("batch.draws++;",""))

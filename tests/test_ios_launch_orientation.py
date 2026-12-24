# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib
import sys
import unittest

IOS = pathlib.Path(__file__).resolve().parents[1] / "packaging/ios"
sys.path.insert(0, str(IOS))
from build import info


class LaunchOrientation(unittest.TestCase):
    def test_play_and_preview_phone_preference_and_ipad_unchanged(self):
        for play in (False, True):
            with self.subTest(play=play):
                metadata = info(play=play)
                phone = metadata["UISupportedInterfaceOrientations"]
                tablet = metadata["UISupportedInterfaceOrientations~ipad"]
                self.assertEqual(phone[0], "UIInterfaceOrientationLandscapeRight")
                self.assertEqual(tablet[0], "UIInterfaceOrientationPortrait")
                self.assertEqual(set(phone), set(tablet))
                self.assertEqual(len(phone), 3)

    def test_geometry_request_has_a_broad_release_and_no_periodic_enforcement(self):
        app = (IOS / "App.m").read_text()
        guard = (IOS / "LaunchOrientation.h").read_text()
        self.assertEqual(app.count("[self preferInitialSceneLandscape]"), 1)
        self.assertNotIn("supportedInterfaceOrientationsForWindowScene:", app)
        self.assertIn("_didConsiderLaunchOrientation = YES", app)
        self.assertIn("initWithInterfaceOrientations:g3NormalPhoneOrientations()", app)
        self.assertIn("initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscape", app)
        self.assertIn("resetTouchControls];", app.split("didUpdateEffectiveGeometry:", 1)[1])
        self.assertIn("!geometry.isInterfaceOrientationLocked", guard)
        self.assertIn("UIUserInterfaceIdiomPhone", guard)
        self.assertIn("UIInterfaceOrientationMaskPortrait | UIInterfaceOrientationMaskLandscape", guard)

"""Device packaging tests with synthetic identities and no local keys or game data."""
from datetime import datetime, timedelta, timezone
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packaging/ios"))
from build import info
import play_deps
from sign_play import entitlements


class PlayBuild(unittest.TestCase):
    def setUp(self):
        self.identity = hashlib.sha1(b"fixture").hexdigest()
        self.profile = {
            "Platform": ["iOS"],
            "ProvisionedDevices": ["test-device"],
            "DeveloperCertificates": [b"fixture"],
            "ApplicationIdentifierPrefix": ["EXAMPLE"],
            "Entitlements": {"application-identifier": "EXAMPLE.*",
                             "com.apple.developer.team-identifier": "EXAMPLE",
                             "get-task-allow": True},
            "ExpirationDate": datetime.now(timezone.utc).replace(tzinfo=None) + timedelta(days=2),
        }

    def test_one_container_and_explicit_application_identifier(self):
        bundle = info(play=True)["CFBundleIdentifier"]
        self.assertEqual(info(True, play=True), info(play=True))
        self.assertNotIn(bundle, [info()["CFBundleIdentifier"], info(True)["CFBundleIdentifier"]])
        approved = entitlements(self.profile, self.identity, "test-device")
        self.assertEqual(approved["application-identifier"], "EXAMPLE." + bundle)
        self.profile["Entitlements"]["application-identifier"] = "EXAMPLE." + bundle
        self.assertEqual(approved, entitlements(self.profile, self.identity, "test-device"))

    def test_incompatible_profile(self):
        for identity, device in ((self.identity, "other-device"), ("bad", "test-device")):
            with self.assertRaises(ValueError):
                entitlements(self.profile, identity, device)
        self.profile["Entitlements"]["application-identifier"] = "EXAMPLE.org.other.*"
        with self.assertRaises(ValueError):
            entitlements(self.profile, self.identity, None)
        self.profile["Entitlements"]["application-identifier"] = "EXAMPLE.*"
        self.profile["ExpirationDate"] = datetime(2001, 1, 1)
        with self.assertRaises(ValueError):
            entitlements(self.profile, self.identity, None)

    def test_corrupt_dependency_never_extracted(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "ffmpeg.tar").write_bytes(b"short download")
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                play_deps.unpack(root, "ffmpeg")
            self.assertFalse((root / "fmt").exists())

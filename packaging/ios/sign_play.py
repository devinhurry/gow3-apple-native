#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Sign a verified local --play build with an explicitly supplied registered-device profile."""
import argparse
from datetime import datetime, timezone
import hashlib
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import zipfile

from build import IPA, check_target, info

SIGNED = "GOW3-CUSA01740-Device.ipa"


def entitlements(profile, identity, device):
    if ("iOS" not in profile["Platform"] or not profile.get("ProvisionedDevices") or
            profile["ExpirationDate"] <= datetime.now(timezone.utc).replace(tzinfo=None)):
        raise ValueError("Expected a valid registered-device iOS profile")
    if device and device not in profile["ProvisionedDevices"]:
        raise ValueError("Device is absent from the selected profile")
    if identity.upper() not in {hashlib.sha1(der).hexdigest().upper() for der in profile["DeveloperCertificates"]}:
        raise ValueError("Signing identity is absent from the selected profile")
    allowed = profile["Entitlements"]
    identifier = profile["ApplicationIdentifierPrefix"][0] + "." + info(play=True)["CFBundleIdentifier"]
    pattern = allowed["application-identifier"]
    if pattern != identifier and not (pattern.endswith(".*") and identifier.startswith(pattern[:-1])):
        raise ValueError("The profile does not cover this bundle identifier")
    return {"application-identifier": identifier,
            "com.apple.developer.team-identifier": allowed["com.apple.developer.team-identifier"],
            "get-task-allow": bool(allowed.get("get-task-allow"))}


def sign(root, profile, identity, device=None):
    release = root / "iOS-Play"
    binary = root / "_ios-arm64-build/iphoneos/play-linked"
    settings = plistlib.loads(subprocess.check_output(["security", "cms", "-D", "-i", profile]))
    rights = entitlements(settings, identity, device)
    with tempfile.TemporaryDirectory(dir=release) as tmp:
        stage = Path(tmp)
        app = stage / "Payload/GOW3.app"
        with zipfile.ZipFile(release / IPA) as z:
            for entry in z.infolist():
                if (not entry.filename.startswith("Payload/GOW3.app/") or ".." in Path(entry.filename).parts
                        or entry.is_dir() or entry.filename.endswith((".dylib", ".img", ".mobileprovision"))):
                    raise ValueError("Unexpected IPA contents")
                z.extract(entry, stage)
        exe = app / "GOW3"
        if (plistlib.loads((app / "Info.plist").read_bytes()) != info(play=True) or
                not plistlib.loads((app / "Game/Pair.plist").read_bytes()).get("play") or
                exe.read_bytes() != binary.read_bytes()):
            raise ValueError("Expected the most recent local iOS play build")
        exe.chmod(0o755)
        check_target(exe, availability=binary.with_suffix(".availability"))
        shutil.copyfile(profile, app / "embedded.mobileprovision")
        claims = stage / "Entitlements.plist"
        claims.write_bytes(plistlib.dumps(rights))
        subprocess.run(["codesign", "--force", "--sign", identity, "--timestamp=none", "--entitlements",
                        claims, "--generate-entitlement-der", app], check=True)
        ipa = stage / SIGNED
        with zipfile.ZipFile(ipa, "w", zipfile.ZIP_DEFLATED, compresslevel=2) as z:
            for path in sorted(app.rglob("*")):
                if path.is_file():
                    z.write(path, path.relative_to(stage))
        unpack = stage / "check"
        subprocess.run(["ditto", "-x", "-k", ipa, unpack], check=True)
        checked = unpack / "Payload/GOW3.app"
        subprocess.run(["codesign", "--verify", "--strict", "--deep", checked], check=True)
        signed = subprocess.check_output(["codesign", "-d", "--xml", "--entitlements", "-", checked],
                                         stderr=subprocess.DEVNULL)
        if plistlib.loads(signed) != rights or (checked / "embedded.mobileprovision").read_bytes() != profile.read_bytes():
            raise ValueError("Device archive failed signature metadata verification")
        ipa.replace(release / SIGNED)
    print("Verified device package", release / SIGNED)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--profile", required=True, type=Path)
    parser.add_argument("--identity", required=True, help="Certificate fingerprint from security find-identity")
    parser.add_argument("--device", help="Check this device UDID against the profile")
    args = parser.parse_args()
    sign(args.root.resolve(), args.profile.resolve(), args.identity, args.device)


if __name__ == "__main__":
    main()

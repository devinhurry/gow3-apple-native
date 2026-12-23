# SPDX-License-Identifier: GPL-2.0-or-later
"""Offscreen integration of the production ownership methods with MetalReplay."""
import os
from pathlib import Path
import platform
import subprocess
import tempfile
import unittest

ROOT = Path(os.environ.get("G3_OWNER_SOURCE_ROOT", Path(__file__).resolve().parents[1]))
IOS = ROOT / "packaging/ios"
FIXTURE = Path(__file__).with_name("mac_texture_owner.m")


def part(text, start, stop):
    i = text.index(start)
    return text[i:text.index(stop, i)]


@unittest.skipUnless(platform.system() == "Darwin" and platform.machine() == "arm64"
                     and int(platform.mac_ver()[0].split(".")[0]) >= 26, "Metal 4 requires Apple Silicon and macOS 26")
class MacTextureOwner(unittest.TestCase):
    def test_real_owner_and_replay(self):
        with tempfile.TemporaryDirectory(prefix="g3-owner-") as tmp:
            temp = Path(tmp)
            screen = (IOS / "Screen.m").read_text()
            geo = (IOS / "Geometry.inc").read_text()
            (temp / "OwnerHelpers.inc").write_text(
                part(screen, "static id<MTLTexture> g3BGR(", "static void requestDraw(") +
                part(screen, "@interface G3Pass", "#include \"TextureOwnerState.h\"").rsplit("#if", 1)[0])
            (temp / "OwnerFinish.inc").write_text(part(
                geo, "- (BOOL)finishGeometry:(G3Reason)", "// Start a new encoder"))
            binary = temp / "owner"
            cmd = ["xcrun","--sdk","macosx","clang","-arch","arm64","-mmacosx-version-min=26.0",
                   "-fobjc-arc","-fblocks","-I",IOS,"-I",temp,"-I",ROOT, FIXTURE,
                   *(IOS / name for name in ("MetalReplay.m","Timeline.m","MobileLifecycle.c","MobileLog.c")),
                   "-framework","Foundation","-framework","Metal","-o",binary]
            run = subprocess.run(cmd,text=True,capture_output=True,timeout=60)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            run = subprocess.run([binary],text=True,capture_output=True,timeout=30,
                                 env=dict(os.environ,MTL_DEBUG_LAYER="1"))
            if run.returncode == 77:
                self.skipTest("Metal 4 and Apple5 required")
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            self.assertNotIn("Validation Error",run.stderr)
            for mode in (0,1):
                self.assertIn(f"PASS: actual texture owner and in-flight readbacks recording={mode}",run.stdout)

# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import hashlib
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
IOS=ROOT/"packaging/ios"
sys.path.insert(0,str(IOS))
from build import pin
from images import pack_image


class LauncherWiring(unittest.TestCase):
    def test_filename_is_not_an_authority(self):
        app=(IOS/"App.m").read_text()
        self.assertNotIn("shaderVariantName",app)
        self.assertIn("G3ProbeVolume(url,self->_pins)",app)
        self.assertIn("G3VerifyGraphicsCandidate",app)
        self.assertIn("stableURLOrder",app)
        self.assertIn("NSURLIsSymbolicLinkKey",app)
        self.assertIn("shortShaderFingerprint(_pins",app)
        self.assertIn("shortImageSHA(G3GraphicsImageSHA256",app)
        launch=(IOS/"Volumes.m").read_text().split("NSDictionary *G3ReadVolumes",1)[1]
        self.assertIn("pairedShaderImage(gpu,pins)",launch)

    def test_alias_reuses_inode_and_never_overwrites_existing(self):
        from play import graphics_filename_alias
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp); image=d/"shaders.img"; image.write_bytes(b"old")
            pins={"seed_fingerprint":"2c5209"+"0"*58}
            alias=graphics_filename_alias(image,pins)
            self.assertEqual(alias.name,"shaders-2c5209.img")
            self.assertTrue(alias.samefile(image))
            fresh=d/"new"; fresh.write_bytes(b"new")
            fresh.replace(image)
            self.assertIsNone(graphics_filename_alias(image,pins))
            self.assertEqual(alias.read_bytes(),b"old")
            self.assertEqual(image.read_bytes(),b"new")


@unittest.skipUnless(os.environ.get("GOW3_TOUCHNX") and shutil.which("xcrun"),"requires TouchNX image builder and Xcode")
class VolumeDiscovery(unittest.TestCase):
    def test_real_format_detection_full_identity_and_no_symlink(self):
        tn=Path(os.environ["GOW3_TOUCHNX"])
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp)
            stamp=d/"stamp";stamp.write_bytes(b"5"*64+b"\n")
            blob=d/"data";blob.write_bytes(b"TEST_UNCHANGED_IMAGE_INDEX")
            other=d/"other";other.write_bytes(b"old seed shape")
            renamed=d/"任意名称.dat"
            pack_image(tn,renamed,d/"a",[("graphics/fingerprint.txt",stamp),("graphics/native.plist",blob)])
            changed=d/"copy.img"
            raw=renamed.read_bytes().replace(blob.read_bytes(),b"X"+blob.read_bytes()[1:],1)
            changed.write_bytes(raw)
            self.assertEqual(pin(renamed),pin(changed))
            game=d/"shaders-558866e1.img"
            pack_image(tn,game,d/"b",[("romfs/EXEC/WAD/PS4_LE/SHELL.WAD",blob)])
            wrong=d/"another.img"
            pack_image(tn,wrong,d/"c",[("graphics/fingerprint.txt",stamp),("graphics/native.plist",other)])
            symlink=d/"external.img"; symlink.symlink_to(renamed)
            info=d/"Pair.plist"
            info.write_bytes(plistlib.dumps(dict(shaders=pin(renamed),seed_fingerprint="5"*64,
                                                  shader_image_sha256=hashlib.sha256(renamed.read_bytes()).digest())))
            exe=d/"probe"
            subprocess.run(["xcrun","clang","-Wno-deprecated-declarations","-fobjc-arc","-I",str(IOS),
                            "-I",str(tn/"core/resources"), str(ROOT/"tests/ios_volume_discovery.m"),
                            str(IOS/"Volumes.m"),str(IOS/"Blocks.c"),"-framework","Foundation","-lcompression","-lz","-o",str(exe)],check=True)
            subprocess.run([exe,info,renamed,changed,game,wrong,symlink],check=True)

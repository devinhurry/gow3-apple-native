# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

IOS=Path(__file__).resolve().parents[1]/"packaging/ios"
sys.path.insert(0,str(IOS))
import play
import paired_profiles

class PlayImage(unittest.TestCase):
    def test_only_one_image_and_aot_build(self):
        self.assertEqual(list(paired_profiles.ROWS),["play"])
        with tempfile.TemporaryDirectory() as directory:
            work=Path(directory)
            decoder=work/"ff-iphoneos/dist/lib/libavcodec.a"
            decoder.parent.mkdir(parents=True)
            decoder.touch()
            (work/"iphoneos").mkdir()
            (work/"iphoneos/play-linked").touch()
            pins=dict(shader_image_sha256=bytes(32),shader_id="id",seed_fingerprint="seed")
            profile=work/"profile"
            with patch.multiple(play, image_pins=lambda *_:pins, runtime=lambda *a,**k:[],
                                renderer_objects=lambda *_:[], shader_libraries=lambda *_:[],
                                compiler=lambda *_:[], check_graphics=lambda *_:None), \
                 patch.object(play.subprocess,"run") as link, \
                 patch.object(play,"build_objects",return_value=["game.o"]) as build, \
                 patch.dict(play.os.environ,{"G3_INCREMENTAL_COVERAGE_STORE":"","G3_IOS_FIRST_BATTLE_BUILD":""}):
                play.link("iphoneos",work,profile,work,work,1,work,work/"gfx.img")
                build.assert_called_once_with(profile,work,work,"iphoneos",1,play=True,
                                              internal_proof=False,aspect_base=profile)
                self.assertEqual(link.call_args.args[0].count("game.o"),1)

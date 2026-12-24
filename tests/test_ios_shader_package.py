# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise real iPhoneOS compilation, embedded Mach-O sections and paired images."""
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packaging/ios"))
from build import SHADERS, info, pin
from images import pack_image
from shader_package import PREFIX, digest, inspect
from shader_coverage import compare
from test_ios_shader_coverage import fixture, VS, PS


@unittest.skipUnless(os.environ.get("GOW3_TOUCHNX") and shutil.which("xcrun"),
                     "needs Apple iPhoneOS tools and GOW3_TOUCHNX")
class OfflineArtifactTest(unittest.TestCase):
    def library(self, key, code):
        source = self.root/(key+".metal")
        source.write_text("#include <metal_stdlib>\nusing namespace metal;\n"+code)
        air, lib = source.with_suffix(".air"), source.with_suffix(".metallib")
        subprocess.run(["xcrun", "--sdk", "iphoneos", "metal", "-target", "air64-apple-ios26.0",
                        "-std=metal4.0", "-c", source, "-o", air], check=True)
        subprocess.run(["xcrun", "--sdk", "iphoneos", "metallib", air, "-o", lib], check=True)
        return lib.read_bytes()

    def package(self, omit):
        required, model = fixture()
        display = self.library("display", """
            vertex float4 g3_screen_vertex() { return float4(1); }
            fragment float4 g3_screen_fragment() { return float4(0); }
            kernel void g3_read_depth() {}
        """)
        guest = self.library("guest", f"fragment float4 g3_{PS}_0() {{ return float4(0); }}")
        name = f"g3_{VS}_0"
        inputs = {name: (f"vertex float4 {name}() {{ return float4(1); }}\n"
                         f"vertex float4 clip_{name}() {{ return float4(2); }}")}
        if omit:
            del inputs[name]
            model["compiled"]["programs"].pop(name)
            model["layouts"].pop(name)
            # Even the conventional source index is regenerated without the ID.
            model["catalog"].pop(VS)
        library = self.library("extra", "kernel void g3_video_gamma() {}\n"
                               "kernel void g3_ps4_material_detile() {}\n" + "\n".join(inputs.values()))
        packed = self.root/"extra.plist"
        packed.write_bytes(plistlib.dumps(dict(library=library, compiled=model["compiled"],
                                               layouts=model["layouts"], variants={}, fetches={}),
                                          fmt=plistlib.FMT_BINARY))
        binary = self.root/"GOW3"
        subprocess.run(["xcrun", "--sdk", "iphoneos", "clang", "-target", "arm64-apple-ios26.0",
                        "-Wl,-no_adhoc_codesign", "-Wl,-sectcreate,__TEXT,__g3metal,"+str(packed),
                        "-x", "c", "-", "-o", binary], input=b"int main(void) {return 0;}", check=True)
        meta = dict(target="iphoneos", title="CUSA01740", metal="4.0", minimum_os="26.0", deferred=[],
                    programs=[dict(function=k, **v) for k, v in model["programs"].items()],
                    sha256=digest(guest), display_sha256=digest(display))
        rows = [f"{k}\t{offset}\t{length}\t{stage}\t{sha}\t{path}\n"
                for k, (stage, sha, path, offset, length) in model["catalog"].items()]
        data = dict(library=guest, display=display, meta=json.dumps(meta).encode(),
                    programs="".join(rows).encode())
        files = {SHADERS[k]: v for k, v in data.items()}
        files["ShaderCatalog/"+PS+"_0.recipe"] = model["recipes"][f"g3_{PS}_0"]
        entries = []
        for i, (key, blob) in enumerate(files.items()):
            path = self.root/str(i)
            path.write_bytes(blob)
            entries.append(("graphics/"+key, path))
        image = self.root/"shaders.img"
        pack_image(self.tn, image, self.root/"work", entries)
        pair = dict(play=True, shaders=pin(image), **{k: bytes.fromhex(digest(v)) for k, v in data.items()})
        ipa = self.root/"audit.ipa"
        with zipfile.ZipFile(ipa, "w") as z:
            z.write(binary, PREFIX+"GOW3")
            z.writestr(PREFIX+"Info.plist", plistlib.dumps(info(play=True)))
            z.writestr(PREFIX+"Game/Pair.plist", plistlib.dumps(pair))
        # The synthetic main() deliberately has no game renderer class symbols.
        # Keep all CPU, iOS deployment, section, pin and AIR checks enabled.
        with patch("metal_guard.check_graphics"):
            product = inspect(ipa, image, self.tn)
        return compare(required, product)

    def test_real_relink_and_repin_cannot_hide_omission(self):
        self.tn = Path(os.environ["GOW3_TOUCHNX"])
        reports = []
        for omit in (False, True):
            with tempfile.TemporaryDirectory() as root:
                self.root = Path(root)
                reports.append(self.package(omit))
        good, bad = reports
        self.assertEqual(good["status"], "pass", good["issues"])
        self.assertNotEqual(good["product"]["pair"], bad["product"]["pair"])
        self.assertNotEqual(good["product"]["section"], bad["product"]["section"])
        self.assertEqual(bad["status"], "blocked")
        self.assertEqual(bad["issues"]["missing-program"], [VS])

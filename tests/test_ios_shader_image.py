# SPDX-License-Identifier: GPL-2.0-or-later
"""Content identities and deterministic packing of synthetic Play shader images."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

IOS = Path(__file__).resolve().parents[1]/"packaging/ios"
sys.path.insert(0, str(IOS))
import play
import shader_image as image


@unittest.skipUnless(os.getenv("GOW3_TOUCHNX"), "Set GOW3_TOUCHNX to a TouchNX checkout")
class ShaderImage(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.tn = Path(os.environ["GOW3_TOUCHNX"])
        self.rf = image.resources(self.tn)
        self.base = self.root/"base.img"
        self.native = self.root/"native.plist"
        self.output = self.root/"release/shaders.img"
        self.inputs = {
            "guest.metallib": b"MTLBguest", "display.metallib": b"MTLBdisplay",
            "guest.json": b'{"programs":[]}', "AssetIndex/programs.tsv": b"catalog",
            "ShaderCatalog/1.recipe": b"recipe",
        }
        entries = {}
        for n, (name, data) in enumerate(self.inputs.items()):
            p = self.root/str(n)
            p.write_bytes(data)
            entries["graphics/"+name] = self.rf.Span(p)
        self.rf.pack(self.base, entries)
        self.native.write_bytes(plistlib.dumps(dict(library=b"MTLBsupplement", layouts={},
            fetches={}, variants={}, compiled=dict(version=1)), fmt=plistlib.FMT_BINARY))

    def test_touchnx_ids_and_repacking(self):
        previous = self.base.read_bytes()
        pins = image.pack(self.tn, self.base, self.native, self.output)
        self.assertEqual(self.base.read_bytes(), previous)
        self.assertEqual(image.read_native(self.tn, self.output, pins), self.native.read_bytes())
        files = dict(self.inputs, **{"native.plist": self.native.read_bytes()})
        seed = hashlib.sha256()
        for name, data in sorted(files.items()):
            seed.update(name.encode() + b"\0" + hashlib.sha256(data).digest())
        self.assertEqual(pins["seed_fingerprint"], seed.hexdigest())
        catalog = dict(compatibility=image.COMPATIBILITY, files={
            n:dict(size=len(d), sha256=hashlib.sha256(d).hexdigest()) for n,d in files.items()})
        body = json.dumps(catalog, sort_keys=True, separators=(",", ":")).encode()
        self.assertEqual(pins["shader_id"], hashlib.sha256(body).hexdigest())
        packed = self.rf.dm_entries(self.output)
        self.assertEqual(b"".join(packed[image.FINGERPRINT].chunks()), (seed.hexdigest()+"\n").encode())
        again = self.root/"other.img"
        self.assertEqual(pins, image.pack(self.tn, self.output, self.native, again))
        self.assertEqual(again.read_bytes(), self.output.read_bytes())
        self.assertEqual(image.image_pins(self.tn, again), pins)
        with self.assertRaises(ValueError):
            image.pack(self.tn, self.base, self.native, self.base)

    def test_changed_layout_gets_new_number_and_stale_pair_fails(self):
        old = image.pack(self.tn, self.base, self.native, self.output)
        extra = plistlib.loads(self.native.read_bytes())
        extra["layouts"]["g3_0000000000000001_0"] = b"changed"
        self.native.write_bytes(plistlib.dumps(extra, fmt=plistlib.FMT_BINARY))
        other = self.root/"new.img"
        new = image.pack(self.tn, self.base, self.native, other)
        for key in ("seed_fingerprint", "shader_id", "native", "shader_image_sha256"):
            self.assertNotEqual(old[key], new[key])
        with self.assertRaisesRegex(ValueError, "Pair.plist"):
            image.read_native(self.tn, other, old)
        raw = bytearray(other.read_bytes())
        raw[self.rf.dm_entries(other)[image.FINGERPRINT].offset] ^= 1
        other.write_bytes(raw)
        with self.assertRaisesRegex(ValueError, "fingerprint"):
            image.image_pins(self.tn, other)

    def test_automatic_build_and_reuse_without_compiler_cache(self):
        with patch.dict(os.environ, GOW3_IOS_SHADER_CACHE="test-cache"), \
             patch.object(play, "compile_extra", return_value=self.native) as compiler:
            pins = play.prepare_shaders(self.root, self.tn, 3, self.base, self.output)
            copied = self.root/"from-elsewhere/shaders.img"
            self.assertEqual(pins, play.prepare_shaders(self.root, self.tn, 3, self.output, copied, prebuilt=True))
            self.assertEqual(copied.read_bytes(), self.output.read_bytes())
            compiler.assert_called_once_with(self.root, "iphoneos", 3, "test-cache", {})
        with patch.dict(os.environ, GOW3_IOS_SHADER_CACHE=""), \
             patch.object(play, "compile_extra", side_effect=AssertionError("unexpected compilation")):
            copy = self.root/"copied.img"
            self.assertEqual(pins, play.prepare_shaders(self.root, self.tn, 3, self.output, copy))
            self.assertEqual(copy.read_bytes(), self.output.read_bytes())
            with self.assertRaisesRegex(ValueError, "combined Play"):
                play.prepare_shaders(self.root, self.tn, 3, self.base, copy)
            self.assertEqual(copy.read_bytes(), self.output.read_bytes())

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
import prebake_index
import prebake_metal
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

    def test_staged_seed_changes_only_the_full_paired_image_digest(self):
        import pso_seed
        original = image.pack(self.tn, self.base, self.native, self.output)
        seed = self.root / "pso_manifest.tsv"
        row = pso_seed.canonical("C", ["fixture-compute", ["C", [0, "known_compute"]], "C"])
        seed.write_bytes(pso_seed.encode([row], original["shader_id"]))
        updated = self.root / "with-seed.img"
        with patch("metal_exports.exports", return_value={"known_compute": "compute"}):
            pins = image.pack(self.tn, self.output, None, updated, pso_manifest=seed)
        self.assertEqual(pins["shader_id"], original["shader_id"])
        self.assertEqual(pins["seed_fingerprint"], original["seed_fingerprint"])
        self.assertNotEqual(pins["shader_image_sha256"], original["shader_image_sha256"])
        manifest = self.rf.dm_entries(updated)[pso_seed.MEMBER]
        self.assertEqual(b"".join(manifest.chunks()), seed.read_bytes())
        with self.assertRaisesRegex(ValueError, "Pair.plist"):
            image.read_native(self.tn, updated, original)

        # A validated default table for another exact image cannot prevent a
        # new image build or follow it; an explicitly supplied mismatch fails.
        seed.write_bytes(pso_seed.encode([row], "2"*64))
        other = self.root / "new-unseeded.img"
        with patch.object(image, "SOURCE_SEED", seed):
            new = image.pack(self.tn, self.output, None, other)
        self.assertEqual(new, original)
        with self.assertRaisesRegex(ValueError, "matching shader-image identity"):
            image.pack(self.tn, self.output, None, other, pso_manifest=seed)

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

    @unittest.skipUnless(sys.platform == "darwin", "requires iPhoneOS Metal tools")
    def test_attach_prebake_to_combined_image_and_reuse_it_verbatim(self):
        original = image.pack(self.tn, self.base, self.native, self.output)
        source = b"#include <metal_stdlib>\nusing namespace metal;\nfragment float4 g3_live() { return float4(1); }"
        lib = prebake_metal.PrebakeMetal(self.root/"metal").compile(source, "fragment")
        blob = self.root/"fixture.gcn"
        blob.write_bytes(b"GCNS structural fixture")
        entry = dict(id="a"*16, ids=["a"*16], key="1", stage="fragment", length=32, code_sha256="1"*64,
                     library=lib, lib_sha=prebake_index.sha(lib.read_bytes()),
                     blob=blob, blob_sha=prebake_index.sha(blob.read_bytes()))
        bank = self.root/"prebake.bin"
        prebake_index.write(bank, "3"*64, [entry])
        release, copy = self.root/"guarded.img", self.root/"copy.img"
        with patch.dict(os.environ, GOW3_IOS_PREBAKE=str(bank), GOW3_IOS_SHADER_CACHE=""), \
             patch.object(play, "compile_extra", side_effect=AssertionError("unexpected compilation")):
            latest = play.prepare_shaders(self.root, self.tn, 1, self.output, release)
            self.assertNotEqual(original["seed_fingerprint"], latest["seed_fingerprint"])
            self.assertEqual(original["native"], latest["native"])
            span = self.rf.dm_entries(release)[prebake_index.MEMBER]
            self.assertEqual(b"".join(span.chunks()), bank.read_bytes())
            copy_pins = image.pack(self.tn, self.base, self.native, copy, prebake=bank)
            self.assertEqual(latest, copy_pins)
            bank.write_bytes(b"unusable")
            with self.assertRaises(ValueError):
                play.prepare_shaders(self.root, self.tn, 1, self.output, release)
            self.assertEqual(latest, play.prepare_shaders(self.root, self.tn, 1, release, copy, prebuilt=True))
            self.assertEqual(release.read_bytes(), copy.read_bytes())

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

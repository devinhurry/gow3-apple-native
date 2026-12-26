# SPDX-License-Identifier: GPL-2.0-or-later
"""Repeat builds and authenticated AIR reuse with synthetic inputs."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packaging/ios"))
import aot
from air_cache import AirCache
from incremental_coverage import NeedFullAudit
import play_aspect


class PackagingCache(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))

    def test_adaptive_emit_inputs_and_source_integrity(self):
        base = self.root / "aot"
        base.mkdir()
        compiler = self.root / "compiler"
        for p in (compiler, base/"functions.tsv", base/"offsets.txt"):
            p.write_bytes(b"original")

        def emit(boot, profile, tool, stage, focal, *, adaptive):
            self.assertTrue(adaptive)
            out = stage / "aot"
            out.mkdir()
            files = ["recomp.c"] + [f"recomp_{i:05}.c" for i in range(36)]
            for name in files:
                (out/name).write_bytes(boot)
            return {name: hashlib.sha256(boot).hexdigest() for name in files}

        def sources(boot=b"boot"):
            return aot.adaptive_sources(boot, self.root, compiler, self.root)

        with patch.object(play_aspect, "emit", side_effect=emit) as generator:
            original = sources()
            self.assertEqual(sources(), original)
            self.assertEqual(generator.call_count, 1)
            self.assertNotEqual(sources(b"changed"), original)
            for p in (compiler, base/"functions.tsv", base/"offsets.txt"):
                p.write_bytes(b"modified")
                self.assertNotEqual(sources(), original)
                p.write_bytes(b"original")
            self.assertEqual(generator.call_count, 5)
            (original/"recomp.c").write_bytes(b"oops")
            with self.assertRaisesRegex(ValueError, "Invalid cached Play sources"):
                sources()

    def test_air_binds_content_tools_and_bank_and_preserves_integer_slots(self):
        layout = {"g3_live": {"textures": {13: "t", 2: "s"}, "buffer_names": {0: "data"},
                              "access": {"texture": {13: "read"}}, "samplers": [2]}}
        compute = Mock(return_value=layout)
        directory = self.root/"cache"
        with patch.object(AirCache, "_tools", return_value="v1") as tools, \
             patch("incremental_coverage.subprocess.check_output", return_value='"IOPlatformUUID" = "abcdef01-2345-6789-abcd-ef0123456789"'):
            with AirCache(directory, create=True) as cache:
                cache.reflect("guest", "hash", 1, compute)
            with AirCache(directory) as cache:
                self.assertEqual(cache.reflect("guest", "hash", 1, compute), layout)
                compute.assert_called_once()
                cache.reflect("guest", "other", 1, compute)
                cache.reflect("supplement", "hash", 1, compute)
                tools.return_value = "v2"
                cache.reflect("guest", "hash", 1, compute)
                self.assertEqual(compute.call_count, 4)
                path = cache.path(dict(air_bank="guest", content="hash", tools="v2"))
                data = json.loads(path.read_text())
                data["body"]["audit"] = {}
                path.write_text(json.dumps(data))
                with self.assertRaises(NeedFullAudit):
                    cache.reflect("guest", "hash", 1, compute)
                self.assertEqual(compute.call_count, 4)

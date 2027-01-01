# SPDX-License-Identifier: GPL-2.0-or-later
"""Synthetic GCN layout, paired library and PSO checks."""
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'packaging/ios'))
import prebake_index as index
from prebake_metal import PrebakeMetal
import pso_seed
from refresh_lights import rebuild, retarget
from shader_image import verify_vertex_refresh
from vertex_lighting import uniform_lights


def sample():
    args = b', '.join(b'const device _7& ssbo_%d [[buffer(%d)]]' % (i, i) for i in range(1, 4))
    header = (b'#include <metal_stdlib>\nstruct _7\n{\n    uint data[1];\n};\n'
              b'vertex g3_live_out g3_live(' + args + b')\n{\n')
    loops = [b'    for (;;)\n    {\n        uint i = j * 48u;\n' +
             b'        x += i < n ? ssbo_3.data[i] : 0u;\n' * words + b'    }\n'
             for words in (8, 5, 11, 8, 8)]
    return header + b''.join(loops) + b'}\n'


class VertexLighting(unittest.TestCase):
    def test_refresh_preserves_all_specializations_and_routes(self):
        vertex = dict(stage="vertex", library="old", gcn="program", ids=["v", "alias"])
        fragment = dict(stage="fragment", library="ps", gcn="other", ids=["f"])
        old = dict(requirements_sha256="required", routes=3, objects=[vertex, fragment])
        new_vs = dict(vertex, library="new")
        new = dict(old, objects=[new_vs, fragment])
        mapping = {"old": "new"}
        verify_vertex_refresh(old, new, mapping)
        for bad in (dict(new, requirements_sha256="changed"), dict(new, routes=4),
                    dict(new, objects=[new_vs]), dict(new, objects=[fragment, new_vs]),
                    dict(new, objects=[dict(new_vs, ids=["v"]), fragment]),
                    dict(new, objects=[dict(new_vs, gcn="different"), fragment]),
                    dict(new, objects=[new_vs, dict(fragment, library="changed")])):
            with self.assertRaises(ValueError):
                verify_vertex_refresh(old, bad, mapping)
        with self.assertRaises(ValueError):
            verify_vertex_refresh(old, new, {"old": "new", "extra": "unused"})

    def test_only_uniform_declarations_change(self):
        s = sample()
        expected = s.replace(b'const device _7& ssbo_2', b'constant _7& ssbo_2').replace(
            b'const device _7& ssbo_3', b'constant _7& ssbo_3')
        self.assertEqual(uniform_lights(s), expected)
        self.assertEqual(uniform_lights(expected), expected)
        alias = s.replace(b'_7& ssbo_2', b'void* alias')
        self.assertEqual(uniform_lights(alias), alias.replace(b'const device _7& ssbo_3', b'constant _7& ssbo_3'))

    def test_unknown_layout_is_untouched(self):
        for before, after in [(b'vertex ', b'fragment '), (b'48u;', b'16u;'), (b'uint data', b'float data'),
                              (b'buffer(3)', b'buffer(4)'), (b'ssbo_3.data', b'other.data'),
                              (b'const device _7& ssbo_3', b'device _7& ssbo_3')]:
            code = sample().replace(before, after, 1)
            self.assertEqual(uniform_lights(code), code)

    def test_only_bank_three_vertex_is_retargeted(self):
        old, new, key, target = ('a'*64, 'b'*64, 'c'*64, 'd'*64)
        render = ['key', [[3, key], [3, key], [1,0,0,1,1,3,0,0,0,0,0,0], [[0]*9]*8, [], []]]
        compute = ['kernel', ['C', [3, key]], 'C']
        rows = [('R', render), ('C', compute)]
        data = pso_seed.encode(pso_seed.merge_rows([rows]), old)
        out = retarget(data, old, new, {key: target})
        render[1][0][1] = target
        self.assertEqual(pso_seed.parse(out, pso_seed.SEED_MAGIC, new), rows)
        with self.assertRaises(ValueError):
            retarget(data, new, old, {})

    @unittest.skipUnless(sys.platform == 'darwin', 'iPhoneOS Metal compiler')
    def test_relocate_shared_library_and_keep_fragment(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            compiler = PrebakeMetal(root/'air')

            def library(stage, color):
                src = ('#include <metal_stdlib>\nusing namespace metal;\n' + stage +
                       ' float4 g3_live() {return float4(' + color + ');}\n')
                return compiler.compile(src.encode(), stage)

            vs, fs = library('vertex', '1'), library('fragment', '1')
            alternate = library('vertex', '2').read_bytes()
            bank, changed = root/'a', root/'b'
            records = []
            for number, lib in enumerate([vs, fs, vs]):
                key = f'{number + 1:016x}'
                blob = b'GCNS' + key.encode()*200
                records.append(dict(id=key, ids=[key], key=key, stage='vertex' if lib == vs else 'fragment',
                                    length=64, code_sha256='4'*64, blob=blob, library=lib,
                                    blob_sha=index.sha(blob), lib_sha=index.sha(lib.read_bytes())))
            index.write(bank, 'a'*64, records)
            span = SimpleNamespace(path=bank, offset=0, size=bank.stat().st_size)
            mapping = rebuild(span, changed, lambda n: alternate)
            self.assertEqual(mapping, {index.sha(vs.read_bytes()).hex(): index.sha(alternate).hex()})
            a, b = index.inspect(bank), index.inspect(changed)
            for row in a['objects']:
                row['library'] = mapping.get(row['library'], row['library'])
            self.assertEqual(a, b)
            with self.assertRaisesRegex(ValueError, 'Ambiguous'):
                rebuild(span, root/'conflict', lambda n: alternate if not n else None)

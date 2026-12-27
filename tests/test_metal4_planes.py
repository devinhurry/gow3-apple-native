"""Mac Metal 4 version of test_stencil_plane.mm, using offline test shaders."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SHADER = """#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint i [[vertex_id]]) { return float4(i==1?3.0:-1.0,i==2?3.0:-1.0,0.0,1.0); }
fragment float4 fs(){return float4(0.25);}
"""


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64",
                     "native Apple Silicon required")
class Metal4Planes(unittest.TestCase):
    def test_stencil_projection(self):
        with tempfile.TemporaryDirectory(prefix="g3-planes-") as folder:
            tmp = Path(folder)
            (tmp / "planes.metal").write_text(SHADER)
            for command in [
                ["metal", "-std=metal4.0", "-c", "planes.metal", "-o", "planes.air"],
                ["metallib", "planes.air", "-o", "planes.metallib"],
                ["clang", "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks",
                 "-DG3_PLAY_ASPECT=1", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "packaging/ios",
                 ROOT / "tests/metal4_planes.m", "-framework", "Metal",
                 "-framework", "Foundation", "-o", "probe"],
            ]:
                subprocess.run(["xcrun", "--sdk", "macosx", *command],
                               cwd=tmp, check=True, timeout=60)
            result = subprocess.run([tmp / "probe", tmp / "planes.metallib"],
                                    env=dict(os.environ, MTL_DEBUG_LAYER="1"),
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("4096 identical", result.stdout)

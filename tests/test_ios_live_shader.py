# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the native Metal 4 fixture with play_deps.py --host outputs."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / "packaging/ios"


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64"
                     and os.getenv("GOW3_TEST_PLAY_DEPS"),
                     "requires Apple Silicon, Metal 4 and GOW3_TEST_PLAY_DEPS")
class LiveShader(unittest.TestCase):
    def test_live_specializations(self):
        deps = Path(os.environ["GOW3_TEST_PLAY_DEPS"]).resolve()
        build = deps/"shaders-macosx"
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp)/"live"
            subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++23", "-O2",
                            "-fobjc-arc", "-target", "arm64-apple-macos26", "-I", IOS, "-I",
                            deps/"ps4-native-mac/3rdparty/gcn-recompiler/include",
                            "-I", deps/"spirv-cross", ROOT/"tests/ios_live_shader.mm",
                            IOS/"LiveShader.cpp", build/"gcn/libgcn_recompiler.a",
                            *(build/"cross"/("libspirv-cross-"+name+".a")
                              for name in ("msl", "glsl", "core")),
                            "-framework", "Foundation", "-framework", "Metal", "-o", binary],
                           check=True)
            run = subprocess.run([binary], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            self.assertIn("fresh descriptors, view change", run.stdout)

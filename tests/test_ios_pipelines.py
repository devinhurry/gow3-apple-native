"""Compile and exercise the isolated native Metal 4 pipeline cache."""
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "packaging/ios/MetalPipelines.m"
HEADER_DIR = ROOT / "packaging/ios"
HARNESS = ROOT / "tests/ios_pipelines.m"
SHADER = """\
#include <metal_stdlib>
using namespace metal;
struct VertexIn { float4 position [[attribute(0)]]; };
vertex float4 g3_test_vertex(VertexIn v [[stage_in]]) { return v.position; }
fragment float4 g3_test_fragment() { return float4(0.2, 0.4, 0.6, 1.0); }
"""


@unittest.skipUnless(sys.platform == "darwin" and shutil.which("xcrun"), "requires Xcode")
class MetalPipelineCache(unittest.TestCase):
    def run_command(self, *args):
        return subprocess.run(args, cwd=ROOT, check=True, capture_output=True, text=True, timeout=120)

    def test_ios_arm64_sdk_build(self):
        with tempfile.TemporaryDirectory() as folder:
            self.run_command(
                "xcrun", "--sdk", "iphoneos", "clang", "-fobjc-arc", "-fblocks",
                "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-miphoneos-version-min=26.0",
                "-c", str(SOURCE), "-o", str(Path(folder) / "MetalPipelines.o"),
            )

    @unittest.skipUnless(platform.machine() == "arm64", "requires native Apple Silicon")
    def test_macos_arm64_pipeline_cache(self):
        with tempfile.TemporaryDirectory() as folder:
            temp = Path(folder)
            shader = temp / "fixture.metal"
            shader.write_text(SHADER)
            self.run_command("xcrun", "-sdk", "macosx", "metal", "-c", str(shader), "-o", str(temp / "fixture.air"))
            self.run_command("xcrun", "-sdk", "macosx", "metallib", str(temp / "fixture.air"), "-o", str(temp / "fixture.metallib"))
            self.run_command(
                "xcrun", "--sdk", "macosx", "clang", "-fobjc-arc", "-fblocks",
                "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-mmacosx-version-min=26.0",
                "-I", str(HEADER_DIR), str(HARNESS), str(SOURCE), "-framework", "Foundation",
                "-framework", "Metal", "-o", str(temp / "pipelines"),
            )
            result = subprocess.run(
                [str(temp / "pipelines"), str(temp / "fixture.metallib"), str(temp / "manifest.json")],
                cwd=ROOT, capture_output=True, text=True, timeout=120,
            )
            if result.returncode == 77:
                self.skipTest("Metal 4 GPU unavailable")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("Metal 4 pipeline cache checks passed", result.stdout)


if __name__ == "__main__":
    unittest.main()

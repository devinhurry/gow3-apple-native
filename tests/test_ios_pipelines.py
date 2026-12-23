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
ARCHIVE = ROOT / "packaging/ios/MetalArchive.m"
HEADER_DIR = ROOT / "packaging/ios"
HARNESS = ROOT / "tests/ios_pipelines.m"
SHADER = """\
#include <metal_stdlib>
using namespace metal;
struct VertexIn { float4 position [[attribute(0)]]; };
vertex float4 g3_test_vertex(VertexIn v [[stage_in]]) { return v.position; }
fragment float4 g3_test_fragment() { return float4(0.2, 0.4, 0.6, 1.0); }
kernel void g3_test_compute(device uint *out [[buffer(0)]], uint id [[thread_position_in_grid]]) {
    out[id] = id + 7;
}
"""


@unittest.skipUnless(sys.platform == "darwin" and shutil.which("xcrun"), "requires Xcode")
class MetalPipelineCache(unittest.TestCase):
    def run_command(self, *args):
        return subprocess.run(args, cwd=ROOT, check=True, capture_output=True, text=True, timeout=120)

    def test_ios_arm64_sdk_build(self):
        with tempfile.TemporaryDirectory() as folder:
            for source in (SOURCE, ARCHIVE):
                self.run_command(
                    "xcrun", "--sdk", "iphoneos", "clang", "-fobjc-arc", "-fblocks",
                    "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-miphoneos-version-min=26.0",
                    "-c", str(source), "-o", str(Path(folder) / (source.stem + ".o")),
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
                "-I", str(HEADER_DIR), str(HARNESS), str(SOURCE), str(ARCHIVE), "-framework", "Foundation",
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

            archive = temp / "archive-test"
            outputs = {}
            for mode in ("seed", "append", "reload", "mismatch"):
                result = self.run_command(str(temp / "pipelines"), str(temp / "fixture.metallib"), str(archive), mode)
                outputs[mode] = result.stdout
            self.assertIn("renderHits=0 computeHits=0 compiled=2 writes=1", outputs["seed"])
            self.assertIn("renderHits=1 computeHits=1 compiled=1 writes=1", outputs["append"])
            self.assertIn("renderHits=2 computeHits=1 compiled=0 writes=0", outputs["reload"])
            self.assertEqual(len(list((archive / "pso_archive").glob("*.mtl4a"))), 2)
            manifest = (archive / "pso_user.tsv").read_text()
            self.assertTrue(manifest.startswith("# GOW3-PSO-1\t"))
            self.assertEqual(manifest.count("\nR\t"), 2)
            self.assertEqual(manifest.count("\nC\t"), 1)

            visible = temp / "visible"
            for phase in ("seed", "append", "reload"):
                self.run_command(str(temp / "pipelines"), str(temp / "fixture.metallib"), str(visible), "visible-" + phase)
            user_cache = visible / "Documents/shader-cache"
            archive_files = sorted((user_cache / "pso_archive").glob("*.mtl4a"))
            self.assertEqual(len(archive_files), 2)
            self.assertTrue((user_cache / "pso_user.tsv").is_file())
            self.assertTrue((visible / "private/receipts.plist").is_file())
            self.assertFalse((user_cache / "receipts.plist").exists())
            external = temp / "not-an-archive"
            external.write_bytes(b"ordinary user data")
            first, second = archive_files
            first.unlink()
            first.symlink_to(external)
            second.write_bytes(b"corrupt bytes under known receipt")
            imported = second.with_name(second.name.replace(second.name.split(".")[2], "a" * 36))
            imported.write_bytes(b"unknown file must never reach Metal")
            self.run_command(str(temp / "pipelines"), str(temp / "fixture.metallib"), str(visible), "visible-rebuild-tampered")
            self.assertEqual(external.read_bytes(), b"ordinary user data")
            self.assertTrue(first.is_symlink())
            self.assertEqual(second.read_bytes(), b"corrupt bytes under known receipt")
            self.assertEqual(imported.read_bytes(), b"unknown file must never reach Metal")

            blocked = temp / "blocked"
            outside = temp / "unrelated"
            outside.mkdir()
            (outside / "marker").write_text("unrelated")
            (blocked / "Documents").mkdir(parents=True)
            (blocked / "Documents/shader-cache").symlink_to(outside, target_is_directory=True)
            self.run_command(str(temp / "pipelines"), str(temp / "fixture.metallib"), str(blocked), "visible-blocked")
            self.assertEqual([p.name for p in outside.iterdir()], ["marker"])


if __name__ == "__main__":
    unittest.main()

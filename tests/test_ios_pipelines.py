"""Compile and exercise the isolated native Metal 4 pipeline cache."""
from pathlib import Path
import fcntl
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "packaging/ios/MetalPipelines.m"
MOBILE_ENV = ROOT / "packaging/ios/MobileEnv.c"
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
    def run_command(self, *args, env=None):
        result = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=120, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def test_ios_arm64_sdk_build(self):
        with tempfile.TemporaryDirectory() as folder:
            for mode in ((), ("-DG3_IOS_FIRST_BATTLE=1",)):
                for source in (SOURCE, ARCHIVE, MOBILE_ENV):
                    self.run_command(
                        "xcrun", "--sdk", "iphoneos", "clang", "-fobjc-arc", "-fblocks",
                        "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-miphoneos-version-min=26.0",
                        "-DGOW3_IOS_PLAY=1", *mode, "-c", str(source), "-o", str(Path(folder) / (source.stem + ".o")),
                    )

    def test_shared_archive_policy_build_modes(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            source = path / "policy.c"
            source.write_text('#include "PsoArchivePolicy.h"\n#include <stdio.h>\n'
                              'int main(void) { puts(g3PsoArchiveRequested() ? "on" : "off"); }\n')
            for mode, default in (((), "off"), (("-DGOW3_IOS_PLAY=1",), "on"),
                                  (("-DGOW3_IOS_PLAY=1", "-DG3_IOS_FIRST_BATTLE=1"), "off")):
                app = path / "policy"
                self.run_command("xcrun", "--sdk", "macosx", "clang", "-Wall", "-Wextra", "-Werror",
                                 "-I", str(HEADER_DIR), *mode, str(source), "-o", str(app))
                for choice, benchmark, expected in ((None, None, default), (None, "1", "off"),
                                                      ("0", None, "off"), ("0", "1", "off"),
                                                      ("1", None, "on"), ("1", "1", "on"),
                                                      ("yes", None, "off"), ("", None, "off")):
                    env = {k: v for k, v in os.environ.items()
                           if k not in ("G3_PSO_ARCHIVE", "G3_BENCH_NO_AUTO_CAPTURE")}
                    if choice is not None:
                        env["G3_PSO_ARCHIVE"] = choice
                    if benchmark is not None:
                        env["G3_BENCH_NO_AUTO_CAPTURE"] = benchmark
                    self.assertEqual(self.run_command(str(app), env=env).stdout.strip(), expected)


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
                "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-mmacosx-version-min=26.0", "-DGOW3_IOS_PLAY=1",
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
            untouched = temp / "visible-untouched"
            shutil.copytree(user_cache, untouched / "shader-cache")
            shutil.copytree(visible / "private", untouched / "integrity")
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

            def mac_round(path, phase, choice=None, benchmark=False, obsolete=None):
                path.mkdir(parents=True, exist_ok=True)
                env = dict(os.environ)
                env.pop("G3_PSO_ARCHIVE", None)
                env.pop("G3_MAC_PSO_ARCHIVE", None)
                env.pop("G3_BENCH_NO_AUTO_CAPTURE", None)
                if obsolete is not None:
                    env["G3_MAC_PSO_ARCHIVE"] = obsolete
                env["MTL_DEBUG_LAYER"] = "1"
                if choice is not None:
                    env["G3_PSO_ARCHIVE"] = choice
                if benchmark:
                    env["G3_BENCH_NO_AUTO_CAPTURE"] = "1"
                result = self.run_command(str(temp / "pipelines"), str(temp / "fixture.metallib"),
                                          str(path), "mac-" + phase, env=env)
                print(result.stdout.strip())
                return (path / (phase + ".gpu")).read_bytes()

            local = temp / "mac"
            old = mac_round(local, "off", choice="0")
            base = local / "Caches/GOW3Metal4"
            scope = base / "mac-metal4-pso-v1"
            store = scope / "shader-cache/pso_archive"
            self.assertTrue((base / "pipeline-manifest-v1.json").is_file())
            self.assertFalse(scope.exists())
            cold = mac_round(local, "cold")
            self.assertEqual(cold, old)
            self.assertEqual(mac_round(local, "warm"), cold)
            # Benchmark and invalid override must not start a binary cache.
            self.assertEqual(mac_round(temp / "mac-benchmark", "off", benchmark=True), old)
            self.assertEqual(mac_round(temp / "mac-invalid", "off", choice="yes"), old)
            # The old host-only flag cannot enable or disable the new cache.
            self.assertEqual(mac_round(temp / "mac-legacy-only", "off", benchmark=True, obsolete="1"), old)
            self.assertEqual(mac_round(local, "warm", choice="1", benchmark=True, obsolete="0"), cold)
            archived_before={f.name: f.read_bytes() for f in store.glob("*.mtl4a")}
            # Explicit removal from a real warm cache performs no archive I/O.
            self.assertEqual(mac_round(local, "off", choice="0", obsolete="1"), cold)
            self.assertEqual({f.name: f.read_bytes() for f in store.glob("*.mtl4a")}, archived_before)
            self.assertEqual(len(list(store.glob("*.mtl4a"))), 1)
            self.assertTrue((scope / "integrity/receipts.plist").is_file())
            self.assertTrue((scope / "shader-cache/pso_user.tsv").is_file())
            # Test both archive and its receipts, not merely a copied file
            # with no receipt. Re-tagged shader bytes must reject the key.
            self.assertEqual(mac_round(local, "shader-mismatch"), cold)
            with (scope / "integrity/lease").open("r+") as lease:
                fcntl.flock(lease, fcntl.LOCK_EX | fcntl.LOCK_NB)
                self.assertEqual(mac_round(local, "busy"), cold)
            for file in store.glob("*.mtl4a"):
                file.write_bytes(b"not Metal archive bytes")
            self.assertEqual(mac_round(local, "corrupt"), cold)
            self.assertEqual(mac_round(local, "warm"), cold)

            transferred = temp / "mac-phone-copy"
            transferred_scope = transferred / "Caches/GOW3Metal4/mac-metal4-pso-v1"
            transferred_scope.mkdir(parents=True)
            # 'visible' receipt namespace is the one used by iPhone.
            # The synthetic inputs are identical Mac SDK bytes here, so the
            # platform namespace alone must force a native rebuild.
            shutil.copytree(untouched / "shader-cache", transferred_scope / "shader-cache")
            shutil.copytree(untouched / "integrity", transferred_scope / "integrity")
            self.assertEqual(mac_round(transferred, "phone-namespace"), cold)

            unusable = temp / "mac-blocked"
            unusable_scope = unusable / "Caches/GOW3Metal4/mac-metal4-pso-v1"
            unusable_scope.mkdir(parents=True)
            (unusable_scope / "shader-cache").symlink_to(outside, target_is_directory=True)
            self.assertEqual(mac_round(unusable, "blocked"), cold)
            self.assertEqual([p.name for p in outside.iterdir()], ["marker"])


if __name__ == "__main__":
    unittest.main()

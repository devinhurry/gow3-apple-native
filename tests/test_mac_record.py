"""Compare synchronous and deferred replay on real Metal 4 queues.

Both shaders and all input data are synthetic. The library and executable are
built in a temporary directory; no game or other graphics backend is involved.
"""
from pathlib import Path
import os
import platform
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / "packaging/ios"
SHADER = r"""
#include <metal_stdlib>
using namespace metal;

struct RecordVertex {
    float4 position [[position]];
    uint value [[flat]];
};

vertex RecordVertex record_vertex(uint vertexID [[vertex_id]],
    device const uint *v0 [[buffer(0)]], device const uint *v3 [[buffer(3)]]) {
    const float2 p[] = {float2(-1,-1), float2(3,-1), float2(-1,3)};
    return {float4(p[vertexID],0,1), v0[0] ^ v3[0]};
}

fragment uint4 record_fragment(RecordVertex in [[stage_in]],
    device const uint *f0 [[buffer(0)]], device const uint *f3 [[buffer(3)]],
    device const uint *f25 [[buffer(25)]]) {
    return uint4(in.value, f0[0], f3[0], f25[0]);
}

kernel void record_compute(texture2d<uint, access::read> src [[texture(0)]],
    device const uint *input [[buffer(0)]], device uint4 *output [[buffer(1)]]) {
    uint i=input[0];
    output[0]=src.read(uint2(i%64u,0)) ^ uint4(i,i*3u,~i,0x5a5a5a5au);
}
"""


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64",
                     "native Apple Silicon Metal 4 is required")
class MacRecord(unittest.TestCase):
    def test_recording_matches_synchronous_gpu(self):
        with tempfile.TemporaryDirectory(prefix="g3-record-") as folder:
            tmp = Path(folder)
            source, air = tmp / "record.metal", tmp / "record.air"
            library, binary = tmp / "record.metallib", tmp / "record-test"
            source.write_text(SHADER)
            subprocess.run([
                "xcrun", "--sdk", "macosx", "metal", "-target", "air64-apple-macos26.0",
                "-std=metal4.0", "-c", source, "-o", air,
            ], cwd=ROOT, check=True, timeout=60)
            subprocess.run([
                "xcrun", "--sdk", "macosx", "metallib", air, "-o", library,
            ], cwd=ROOT, check=True, timeout=60)
            subprocess.run([
                "xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks",
                "-Wall", "-Wextra", "-Werror", "-I", IOS,
                ROOT / "tests/mac_record.m", IOS / "MetalReplay.m", IOS / "Timeline.m",
                "-framework", "Foundation", "-framework", "Metal", "-o", binary,
            ], cwd=ROOT, check=True, timeout=60)

            snapshots = []
            for mode in ("0", "1"):
                output = tmp / f"output-{mode}.bin"
                env = os.environ.copy()
                env["DM_NVN_ENC_THREAD"] = mode
                env["DM_NVN_CUT"] = "64"
                env["DM_NVN_CUT_BUSY"] = "1"
                # This test measures results, not the optional GPU diagnostics.
                env.pop("DM_NVN_GPUPROF", None)
                result = subprocess.run([binary, library, output, mode], cwd=ROOT,
                                        env=env, text=True, capture_output=True, timeout=45)
                if result.returncode == 77:
                    self.skipTest(result.stderr.strip() or "Metal 4 device unavailable")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(f"PASS: Metal 4 record mode={mode}", result.stdout)
                self.assertTrue(output.is_file(), result.stdout + result.stderr)
                snapshots.append(output.read_bytes())
                print(result.stdout, end="")
                if result.stderr:
                    print(result.stderr, end="", file=sys.stderr)
            self.assertGreater(len(snapshots[0]), 1_000_000)
            self.assertEqual(snapshots[0], snapshots[1],
                             "synchronous and recorded GPU bytes differ")


if __name__ == "__main__":
    unittest.main()

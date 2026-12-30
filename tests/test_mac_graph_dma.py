# SPDX-License-Identifier: GPL-2.0-or-later
"""Real Play memory and PM4 between Metal 4 producer and consumer."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parent
IOS = ROOT / "packaging/ios"


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64" and
                     int(platform.mac_ver()[0].split(".")[0]) >= 26, "requires Apple Silicon and macOS 26")
class GraphDma(unittest.TestCase):
    def test_metal_to_guest_to_metal(self):
        with tempfile.TemporaryDirectory(prefix="g3-dma-") as tmp:
            folder = Path(tmp)
            objects = []
            host = ["xcrun", "--sdk", "macosx"]
            for path in (TESTS/"mac_compute_memory.c", IOS/"Submit.c", IOS/"CommandStream.cpp",
                         IOS/"MobileLog.c", IOS/"Timeline.m", IOS/"MetalReplay.m", TESTS/"mac_graph_dma.m"):
                compiler = "clang++" if path.suffix == ".cpp" else "clang"
                flags = ["-target", "arm64-apple-macos26.0", "-O2", "-fblocks",
                         "-I", ROOT, "-I", ROOT/"src", "-I", IOS]
                if path.suffix == ".m":
                    flags += ["-fobjc-arc", "-Wall", "-Werror", "-Wno-unused-parameter"]
                else:
                    flags += ["-DG3_MOBILE_TEST", "-DGOW3_HOST_COMPONENT_TEST=1"]
                    if path.name == "mac_compute_memory.c":
                        flags += ["-DGOW3_IOS=1"]
                    if compiler == "clang++":
                        flags += ["-std=c++17"]
                obj = folder / (path.stem + ".o")
                subprocess.run([*host, compiler, *flags, "-c", path, "-o", obj], check=True, timeout=60)
                objects.append(obj)
            binary = folder / "graph-dma"
            subprocess.run([*host, "clang++", *objects, "-framework", "Foundation", "-framework", "Metal",
                            "-Wl,-dead_strip", "-o", binary], check=True, timeout=60)
            for mode in range(4):
                for dedicated in ("0", "1"):
                    with self.subTest(mode=mode, dedicated=dedicated):
                        run = subprocess.run([binary, str(mode)], cwd=folder, capture_output=True, text=True,
                                             env=dict(os.environ, MTL_DEBUG_LAYER="1", G3_PM4_THREAD=dedicated),
                                             timeout=30)
                        self.assertEqual(run.returncode, 0, run.stderr[-1400:])
                        self.assertIn("PASS: Metal 4 producer", run.stdout)
                        if mode:
                            lines = [s for s in run.stdout.splitlines() if s.startswith("render-graph mode=")]
                            self.assertEqual(len(lines), 1)
                            self.assertIn(f"dma=6 native_dma={6 if mode>1 else 0} "
                                          f"dma_direct={2 if mode>1 else 0} dma_fills=2", lines[0])


if __name__ == "__main__":
    unittest.main()

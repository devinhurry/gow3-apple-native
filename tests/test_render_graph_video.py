# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import platform
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / "packaging/ios"


@unittest.skipUnless(platform.system() == "Darwin" and platform.machine() == "arm64",
                     "Metal 4 on Apple Silicon required")
class RenderGraphVideo(unittest.TestCase):
    def test_offscreen_pixels(self):
        with tempfile.TemporaryDirectory(prefix="g3-video-") as tmp:
            work = Path(tmp)
            text = (IOS / "Screen.m").read_text()

            def part(start, stop):
                pos = text.index(start)
                return text[pos:text.index(stop, pos)]

            (work / "VideoHelpers.inc").write_text(
                part("static id<MTLTexture> g3BGR(", "// GOW3 compatibility policy") +
                part("static BOOL encodeVideoOutBlank(", "#if G3_AIR_NATIVE_UI_TRACE"))
            (work / "VideoEncode.inc").write_text(
                part("    // The output is a byte-preserving view", "#if defined(G3_HOST_EOP_PROBE)") +
                part("    if (source) {\n        id<MTL4ComputeCommandEncoder> copy =", "#if G3_PLAY_ASPECT"))
            self.probe(work, "Video.metal", "render_graph_video.m", "PASS: 36 VideoOut comparisons")

    def test_present_storage(self):
        with tempfile.TemporaryDirectory(prefix="g3-present-") as tmp:
            work = Path(tmp)
            text = (IOS / "Screen.m").read_text()
            start = text.index("    G3PresentPool *pool=_presentPool;")
            feedback = text.index("    [options addFeedbackHandler:", start)
            (work / "PresentEncode.inc").write_text(
                text[start:text.index("    __block uint64_t generation=", start)] +
                text[feedback:text.index("        if (retire)", feedback)])
            (work / "PresentPipeline.inc").write_text(
                text[text.index("static MTL4LibraryFunctionDescriptor *function("):
                     text.index("// The guest color export")])
            self.probe(work, "Display.metal", "render_graph_present.m", "PASS: 40 presentation comparisons")

    def probe(self, work, shader, fixture, success):
        for cmd in (
            ["metal", "-std=metal4.0", "-c", IOS / shader, "-o", "video.air"],
            ["metallib", "video.air", "-o", "video.metallib"],
            ["clang", "-arch", "arm64", "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks",
             "-Wall", "-Wextra", "-Werror", "-I", ROOT, "-I", IOS, "-I", work,
             ROOT / "tests" / fixture, "-framework", "Metal", "-framework", "MetalFX",
             "-framework", "QuartzCore", "-framework", "Foundation", "-o", "probe"],
        ):
            subprocess.run(["xcrun", "--sdk", "macosx", *cmd], cwd=work, check=True, timeout=60)
        self.check_pixels(work, success)
        if shader == "Display.metal":
            # On macOS 26.6.2 MetalFX sends globalTraceObjectID to a debug
            # encoder that lacks it, even on the unpooled reference path.
            self.check_pixels(work, "PASS: 8 MetalFX comparisons", "spatial")

    def check_pixels(self, work, success, *args):
        result = subprocess.run([work / "probe", work / "video.metallib", *args], cwd=work, timeout=30,
                                env=dict(os.environ, MTL_DEBUG_LAYER="0" if args == ("spatial",) else "1"), capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("Validation Error", result.stderr)
        self.assertIn(success, result.stdout)

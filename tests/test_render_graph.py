# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import tempfile
import unittest

from mac_battle import render_graph_receipt

TESTS = Path(__file__).resolve().parent


class RenderGraph(unittest.TestCase):
    def test_dependencies_and_handoffs(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "render-graph"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                            "-I", TESTS.parent / "packaging/ios", TESTS / "render_graph.c",
                            "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=10)

    def test_mode_and_coverage(self):
        log = ("render-graph mode=2 ops=5 geometry=4 eligible=3 native=3 changes=2 "
               "filter=2 native_filter=1 raw=2 war=2 waw=0 no_blend=3 no_stencil=0")
        self.assertEqual(render_graph_receipt([log], "mixed")["native_filter"], 1)
        for sample in ([], [log.replace("mode=2", "mode=1")], [log.replace("native=3", "native=2")],
                       [log, log.replace("changes=2", "changes=1")],
                       [log.replace("native_filter=1", "native_filter=3")]):
            with self.assertRaises(ValueError):
                render_graph_receipt(sample, "mixed")
        control = log.replace("mode=2", "mode=1").replace("native=3", "native=0")
        control = control.replace("native_filter=1", "native_filter=0").replace("no_blend=3", "no_blend=0")
        self.assertEqual(render_graph_receipt([control], "observe")["native"], 0)

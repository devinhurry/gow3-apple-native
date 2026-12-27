# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
import pathlib
import subprocess
import sys
import tempfile
import unittest

IOS = pathlib.Path(__file__).resolve().parents[1] / "packaging/ios"
sys.path.insert(0, str(IOS))
import play_effects


class PlayQuality(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "darwin", "requires Apple Foundation")
    def test_preferences_focus_and_msaa(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = pathlib.Path(tmp) / "quality"
            subprocess.run(["xcrun", "clang", "-fobjc-arc", "-Wall", "-Werror", "-I", IOS,
                            pathlib.Path(__file__).with_name("ios_play_quality.m"),
                            "-framework", "Foundation", "-o", binary], check=True)
            subprocess.run([binary], check=True)

    def test_qualified_effect_gates(self):
        body = "void f_11(BbCpu *c) {\nif (rc_cond(c)) goto L_22;\nwork();\nL_22: done();\n}"
        digest = hashlib.sha256(body.encode()).hexdigest()

        def bind(source, effect):
            return play_effects.bind_gate(source, "11", digest, effect, "22")

        bloom = bind(body, "G3Bloom")
        self.assertEqual(bloom.count("!rc_ld("), 3)
        self.assertIn("goto L_22;\nif (rc_cond(c))", bloom)
        self.assertIn("L_22: if (!g3ActiveQuality.enabled[G3SoftParticles]) r[0] &= ~0xffull;",
                      bind(body, "G3SoftParticles"))
        for damaged in ("", body + body, body.replace("work()", "changed()")):
            with self.assertRaises(ValueError):
                bind(damaged, "G3Shadows")
        with self.assertRaises(ValueError):
            play_effects.bind_sources([], None)

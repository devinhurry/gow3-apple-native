# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the full-game controls without a game, shader image or GPU."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import mac_velocity as velocity


class VelocityControls(unittest.TestCase):
    def test_opening_cue_tracks_the_current_scene(self):
        def replay(passes, commits=3):
            return (f"Metal 4 replay at 3600 (60 outputs): GPU 1 ms, worker wait 1 ms, "
                    f"{passes} passes, {commits} commits")

        for scaled in False, True:
            with self.subTest(scaled=scaled):
                c = velocity.FullGame(Path("/unused"), scaled=scaled)
                c.stage, c.skip, c.frame = 4, 2300, 3600
                for line in (replay(24), replay(25, 2), replay(22), replay(23 if scaled else 25)):
                    c.feed(line)
                    self.assertIsNone(c.action())
                size = "1280x720" if scaled else "960x540"
                c.feed(f"Metal 4 scene {size} logical 1280x720 migrated=14")
                c.feed(replay(23 if scaled else 25))
                target, _, phase = c.action()
                self.assertEqual((target, phase), (3603, "prelude"))

    def test_unmodified_velocity_arms_and_separate_scene_runs(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            shader = work / "test.img"
            shader.write_bytes(b"fixture")
            records = {"shaders": velocity.sha(shader)}
            for arm in ("A", "B"):
                (work / arm).mkdir()
                binary = work / arm / "play-test"
                binary.write_text(arm)
                records[arm] = {"binary": velocity.sha(binary)}
            (work / "velocity.json").write_text(json.dumps(records))

            def capture(argv):
                limit = int(argv[argv.index("--fps-limit") + 1])
                env = velocity.battle.benchmark_environment(work, work, fps_limit=limit)
                return (env["G3_SCENE_SIZE"], env["G3_SCENE_DYNAMIC"], env["G3_TEST_VIEWPORT"],
                        env["G3_MAC_FPS_LIMIT"], velocity.battle.Controller(work).scaled)

            def check(arm, *args):
                argv = ["mac_velocity", "run", "--work", tmp, "--rom", tmp, "--bundle", tmp,
                        "--shaders", str(shader), "--run-dir", tmp, "--arm", arm, *args]
                with patch.object(sys, "argv", argv), patch.object(velocity.battle, "main", capture):
                    return velocity.main()

            for arm in ("A", "B"):
                self.assertEqual(check(arm), ("1280x720", "0", "1280x720", "0", False))
            self.assertEqual(check("A", "--height", "432"), ("768x432", "0", "1280x720", "0", True))
            for rate in ("80", "120"):
                self.assertEqual(check("A", "--adaptive-fps", rate), ("1280x720", "1", "1280x720", rate, True))
            for args in (("--height", "360"), ("--adaptive-fps", "120")):
                with self.assertRaisesRegex(ValueError, "fixed 720p"):
                    check("B", *args)

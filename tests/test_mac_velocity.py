# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the full-game controls without a game, shader image or GPU."""
import json
import os
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

import mac_velocity as velocity


class VelocityControls(unittest.TestCase):
    @patch.dict(os.environ, clear=True)
    def test_control_build_does_not_link_the_diagnostic(self):
        import aot
        import play
        import play_effects

        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp) / "work"
            shader = Path(tmp) / "test.img"
            shader.write_bytes(b"image")

            def link(*args, train_aot):
                self.assertFalse(train_aot)
                self.assertNotIn(velocity.VELOCITY, play_effects.GATES[velocity.UNIT])
                dest = work / "macosx"
                source = dest / "aot-O3" / "effects" / velocity.UNIT
                source.parent.mkdir(parents=True)
                source.write_text("control")
                for name in ("play-test", "play-test.map", "shader-image.json"):
                    (dest / name).write_bytes(b"test")
                return dest / "play-test"

            argv = ["mac_velocity", "build", "--control-only", "--work", str(work),
                    "--resources", tmp, "--profile", tmp, "--touchnx", tmp, "--deps", tmp,
                    "--shaders", str(shader)]
            with patch.object(sys, "argv", argv), patch.object(aot, "configure"), \
                    patch.object(play, "link", side_effect=link) as linker:
                self.assertEqual(velocity.main(), 0)
            linker.assert_called_once()
            self.assertEqual(set(json.loads((work / "velocity.json").read_text())), {"A", "shaders"})

    def test_capture_must_be_fresh_and_match_the_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output = root / "run"
            output.mkdir()
            path = root / "pso_seed_capture.tsv"
            key = "1" * 64
            (root / "Pair.plist").write_bytes(plistlib.dumps(dict(shader_id=key)))
            with self.assertRaisesRegex(RuntimeError, "fresh"):
                velocity.save_capture(path, None, root, output)
            row = 'C\t["sample",["C",[0,"work"]],"C"]\n'
            path.write_text("# GOW3-PSO-CAPTURE-1\t" + "2" * 64 + "\n" + row)
            with self.assertRaises(ValueError):
                velocity.save_capture(path, None, root, output)
            path.write_text("# GOW3-PSO-CAPTURE-1\t" + key + "\n" + row)
            with self.assertRaisesRegex(RuntimeError, "fresh"):
                velocity.save_capture(path, velocity.capture_stamp(path), root, output)
            velocity.save_capture(path, None, root, output)
            self.assertEqual(path.read_bytes(), (output / path.name).read_bytes())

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
            battle = velocity.battle
            initial = list(battle.BATTLE)
            window = (battle.WINDOW_START, battle.WINDOW_END)

            def capture(argv):
                limit = int(argv[argv.index("--fps-limit") + 1])
                env = velocity.battle.benchmark_environment(work, work, fps_limit=limit)
                self.assertEqual(env.get("G3_PSO_CAPTURE_SEED"), "1" if "--capture-pso" in sys.argv else None)
                self.assertEqual("--batch-query-post" in argv, "--batch-query-post" in sys.argv)
                if "--late-combat" in sys.argv:
                    self.assertEqual(battle.BATTLE, initial + [(n + 1440, *cmd) for n, *cmd in initial])
                    self.assertEqual((battle.WINDOW_START, battle.WINDOW_END), (2100, 2820))
                    self.assertEqual(min(battle.expected_frames(3551)), 5760)
                else:
                    self.assertEqual(battle.BATTLE, initial)
                    self.assertEqual((battle.WINDOW_START, battle.WINDOW_END), window)
                return (env["G3_SCENE_SIZE"], env["G3_SCENE_DYNAMIC"], env["G3_TEST_VIEWPORT"],
                        env["G3_MAC_FPS_LIMIT"], velocity.battle.Controller(work).scaled)

            def check(arm, *args):
                argv = ["mac_velocity", "run", "--work", tmp, "--rom", tmp, "--bundle", tmp,
                        "--shaders", str(shader), "--run-dir", tmp, "--arm", arm, *args]
                with patch.object(sys, "argv", argv), patch.object(velocity.battle, "main", capture):
                    return velocity.main()

            for arm in ("A", "B"):
                self.assertEqual(check(arm), ("1280x720", "0", "1280x720", "0", False))
                self.assertEqual(check(arm, "--capture-pso"), check(arm))
                self.assertEqual(check(arm, "--late-combat", "--batch-query-post"), check(arm))
            self.assertEqual(check("A", "--height", "432"), ("768x432", "0", "1280x720", "0", True))
            for rate in ("80", "120"):
                self.assertEqual(check("A", "--adaptive-fps", rate), ("1280x720", "1", "1280x720", rate, True))
            for args in (("--height", "360"), ("--adaptive-fps", "120")):
                with self.assertRaisesRegex(ValueError, "fixed 720p"):
                    check("B", *args)

            import aot_profile
            records["A"]["training"] = {"format": 1}
            (work / "velocity.json").write_text(json.dumps(records))
            argv = ["mac_velocity", "run", "--work", tmp, "--rom", tmp, "--bundle", tmp,
                    "--shaders", str(shader), "--run-dir", tmp, "--arm", "A"]

            def train(args):
                env = battle.benchmark_environment(work, work)
                self.assertEqual(env["LLVM_PROFILE_FILE"], "guest.profraw")
                self.assertIn("training", args[args.index("--note") + 1])
                return 0

            with patch.object(sys, "argv", argv), patch.object(aot_profile, "finish_training") as finish:
                with patch.object(battle, "main", return_value=1):
                    self.assertEqual(velocity.main(), 1)
                finish.assert_not_called()
                with patch.object(battle, "main", train):
                    self.assertEqual(velocity.main(), 0)
                finish.assert_called_once_with(work.resolve(), records["A"]["training"])

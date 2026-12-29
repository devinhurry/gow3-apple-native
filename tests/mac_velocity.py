#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Diagnostic Mac replay only. See docs/metal4-velocity-handoff.md."""
import argparse
from functools import partial
import hashlib
import json
import os
from pathlib import Path
import sys
from unittest.mock import patch

import mac_battle as battle

IOS = Path(__file__).resolve().parents[1] / "packaging/ios"
sys.path.insert(0, str(IOS))
UNIT = "recomp_0000b.c"
# The normal empty-list exit follows allocation and still runs cleanup.
# Only the disabled motion-blur path is a candidate. Never patch Metal draws.
VELOCITY = ("175100", "5282d3878109ce56b414767b26bcd4a59fd391c15e7d253075d2c0c92b89ba31",
            "G3MotionBlur", "175557")


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def build(args):
    import aot
    import play
    import play_effects

    if os.getenv("G3_IOS_FIRST_BATTLE_BUILD") == "1":
        raise ValueError("Use adaptive Play, not the fixed first-battle build")
    if aot.optimization("macosx", play=True)[0] != "3":
        raise ValueError("Expected the Play -O3 compiler setting")
    if aot.aot_options(True) != aot.aot_options(True, {}):
        raise ValueError("Disable other AOT experiments for the velocity comparison")
    work = args.work
    work.mkdir()
    aot.configure(work)
    records = {"shaders": sha(args.shaders)}
    gates = play_effects.GATES[UNIT]
    for arm, extra in (("A", ()), ("B", (VELOCITY,))):
        with patch.dict(play_effects.GATES, {UNIT: gates + extra}):
            binary = play.link("macosx", args.resources, args.profile, work,
                               args.touchnx, args.jobs, args.deps, args.shaders)
        source = binary.parent / "aot-O3" / "effects" / UNIT
        count = source.read_text().count("if (!g3ActiveQuality.enabled[G3MotionBlur]) goto L_175557;")
        if count != int(arm == "B"):
            raise RuntimeError(f"Unexpected velocity gate in {arm}")
        dest = work / arm
        dest.mkdir()
        for path in (binary, binary.with_suffix(".map"), binary.parent / "shader-image.json"):
            path.rename(dest / path.name)
        records[arm] = {"binary": sha(dest / binary.name), "unit": sha(source)}
    if records["A"]["binary"] == records["B"]["binary"]:
        raise RuntimeError("Expected distinct A/B executables")
    (work / "velocity.json").write_text(json.dumps(records, indent=2) + "\n")
    return 0


class FullGame(battle.Controller):
    """Wait for the full game's opening cue before the two inputs."""
    def __init__(self, *args, scaled=False, **kwargs):
        super().__init__(*args, **kwargs)
        self.ready = None
        self.scaled = scaled

    def feed(self, line):
        if line.startswith("Metal 4 scene ") and " logical 1280x720 " in line:
            self.scaled = not line.startswith("Metal 4 scene 1280x720 ")
        if self.stage == 4 and not self.anchor and not self.ready:
            m = battle.REPLAY.match(line)
            # With a smaller internal scene the same cue takes two extra
            # passes. Do not fire on the preceding 24-pass movie frames.
            if m and self.scaled and 24.8 <= float(m[4]) <= 25.1 and float(m[5]) == 3:
                self.ready = self.frame
            elif m and not self.scaled and 22.8 <= float(m[4]) <= 23.1:
                self.ready = self.frame
        super().feed(line)

    def action(self):
        if self.stage == 3 and not self.opening and self.frame >= self.previous + 210:
            self.stage = 2
        if self.stage == 4 and not self.anchor and self.pre < 2:
            if not self.ready:
                return None
            target, command, phase = super().action()
            return max(target, self.ready + 3 + self.pre * 10), command, phase
        return super().action()


def run(args):
    if args.arm != "A" and (args.height != 720 or args.adaptive_fps):
        raise ValueError("Velocity B requires fixed 720p with no source cap")
    size = f"{args.height * 16 // 9}x{args.height}"
    note = "velocity " + args.arm
    if args.height != 720 or args.adaptive_fps:
        note = f"scene {size} " + (f"adaptive {args.adaptive_fps}" if args.adaptive_fps else "fixed")
    work = args.work
    records = json.loads((work / "velocity.json").read_text())
    binary = work / args.arm / "play-test"
    if sha(binary) != records[args.arm]["binary"] or sha(args.shaders) != records["shaders"]:
        raise ValueError("Binary or shader image changed")
    home = work / "home"
    home.mkdir(exist_ok=True)
    original = battle.benchmark_environment

    def environment(*a, **kw):
        return dict(original(*a, **kw), CFFIXED_USER_HOME=str(home), G3_SCENE_SIZE=size,
                    G3_SCENE_DYNAMIC="1" if args.adaptive_fps else "0", G3_TEST_VIEWPORT="1280x720", G3_PSO_ARCHIVE="1",
                    G3_PSO_MANIFEST="1")

    intro = battle.INTRO.copy()
    intro[2] = (180, "2000", 6, 128, 128)
    controller = partial(FullGame, scaled=args.height != 720 or bool(args.adaptive_fps))
    with patch.object(battle, "Controller", controller), patch.object(battle, "INTRO", intro), \
            patch.object(battle, "benchmark_environment", environment):
        return battle.main(["run", "--binary", str(binary), "--rom", str(args.rom),
                            "--shaders", str(args.shaders), "--pair", str(args.bundle / "Pair.plist"),
                            "--bundle", str(args.bundle), "--run-dir", str(args.run_dir),
                            "--credits-movie", "--fps-limit", str(args.adaptive_fps), "--single-sample",
                            "--frame-tolerance", "5", "--timeout", "600", "--capture-end",
                            "--gpu-every", str(args.gpu_every), "--note", note])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True)
    for command, inputs in ((build, ("resources", "profile", "touchnx", "deps")),
                            (run, ("rom", "bundle", "run-dir"))):
        p = modes.add_parser(command.__name__)
        p.set_defaults(command=command)
        for key in ("work", "shaders", *inputs):
            p.add_argument("--" + key, type=lambda x: Path(x).resolve(), required=True)
        if command is build:
            p.add_argument("--jobs", type=int, default=4)
        else:
            p.add_argument("--arm", choices=("A", "B"), required=True)
            p.add_argument("--gpu-every", type=int, default=0)
            scene = p.add_mutually_exclusive_group()
            scene.add_argument("--height", type=int, choices=(360, 432, 540, 720), default=720,
                               help="A only: fixed 16:9 internal height, unlocked")
            scene.add_argument("--adaptive-fps", type=int, choices=(80, 120), default=0,
                               help="A only: adaptive scene up to 720p at this source cap")
    args = parser.parse_args()
    return args.command(args)


if __name__ == "__main__":
    sys.exit(main())

# SPDX-License-Identifier: GPL-2.0-or-later
"""Small synthetic receipts. No game assets or Metal device needed."""
import hashlib
from pathlib import Path
import plistlib
import subprocess
import tempfile
import unittest

import mac_battle as battle


def recording(mode=None):
    yield "fixed anchor=3000 start=675 stride=30 count=2 groups=2"
    for job, variants in [(3675, 5), (3705, 0)]:
        yield f"VideoOut guest-eop job={job} accepted={job} slot=1 writerSlot=1 directMatch=1"
        yield f"fixed frame={job} commands=12 buffers=2 passes=3 draws=5 dispatches=1 writes=4"
        order = {"graph": "AA"*5, "verify": "AA"*5, "isolate": "RA"*5, None: "ABABBABAAB"}[mode]
        if mode:
            variants = 0
        for i, arm in enumerate(order):
            if mode == "graph":
                restore = "ABABBABAAB"[i] == "B"
                yield f"fixed graph={job} index={i} state={7 if restore else 0} tables={int(restore)}"
            if arm == "R":
                yield f"fixed raw={job} index={i} repeat={int(i > 0)} live=3 sceneRepeat={2 if i > 0 else 0} sceneLive=4"
                continue
            time = 77 if i < 2 else (9 if variants and arm == "B" else 10)
            yield f"fixed sample={job} index={i} arm={arm} variants={variants} ms={time}.000000 equal=921600"
        yield f"fixed end={job} sceneBindings=1"


class FixedReplay(unittest.TestCase):
    def test_prelude_uses_guest_commands_even_when_host_pass_count_changes(self):
        for low, high in ((31688, 40380), (31824, 40244)):
            control = battle.FixedController(None)
            control.stage, control.skip, control.frame = 4, 2200, 3100
            control.feed(f"GNM submit 3101 dcb=7 bytes={high}")
            control.feed("Metal 4 replay at 3120 (60 outputs): GPU 4.1 ms, worker wait 1.2 ms, 23.0 passes, 3.0 commits")
            self.assertIsNone(control.action())
            control.feed(f"GNM submit 3102 dcb=7 bytes={low}")
            self.assertIsNone(control.action())
            control.frame = 3498
            control.feed(f"GNM submit 3500 dcb=7 bytes={high}")
            self.assertEqual(control.action(), (3586, ["8000", 3, 128, 128], "prelude"))

    def test_post_coverage(self):
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "coverage"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", root / "packaging/ios",
                            root / "tests/post_coverage.c", "-o", exe], check=True)
            subprocess.run([exe], check=True)

    def test_alpha_trials_compare_both_raw_planes_and_distinguish_uncovered_jobs(self):
        rows = []
        for line in recording("verify"):
            if line.startswith("fixed sample="):
                continue
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                variants = int(job == "3675")
                for i, order in enumerate(("OGUH", "OGHU", "GUOH", "UHGO", "HOUG")):
                    for arm in order:
                        diff = int(i > 0 and arm == "O")
                        rows.append(f"fixed alpha={job} round={i} arm={arm} variants={variants} ms=1.000000 "
                                    f"scene={diff} output=0 sceneLive=2 outputLive=1")
                for pair in ("OG", "OU", "OH", "GU", "GH", "UH"):
                    split = int(pair.startswith("O"))
                    rows.append(f"fixed alphaPair={job} pair={pair} scene={split} scenePeak={split} "
                                f"output=0 outputPeak=0 stableScene={split} stableOutput=0")
            rows.append(line)
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(rows, window, "alpha")
        self.assertEqual(result["covered"], 1)
        self.assertEqual(result["repeat_summary"]["O"]["scene"], 4)
        self.assertEqual(result["repeat_summary"]["G"]["scene"], 0)
        self.assertEqual(result["distances"]["GU"]["scene"], 0)
        for old, new in [("variants=1", "variants=0"), ("round=1 arm=U", "round=1 arm=O"), ("stableScene=1", "stableScene=2"),
                         ("scene=1 output=0", "scene=5 output=0"), ("scenePeak=1", "scenePeak=256"),
                         ("scenePeak=1", "scenePeak=0"), ("scene=0 scenePeak=0", "scene=3 scenePeak=1"),
                         ("round=2 arm=G variants=1", "round=2 arm=G variants=2")]:
            with self.subTest(field=old), self.assertRaises(ValueError):
                battle.fixed_receipt([s.replace(old, new) for s in rows], window, "alpha")
        with self.assertRaises(ValueError):
            battle.fixed_receipt(rows[:-1], window, "alpha")

        # Repeated changes confined to a raw sample may disappear on resolve.
        ms = []
        for row in rows:
            ms.append(row)
            if row.startswith("fixed alpha="):
                _, job, round_, arm, *_ = row.split()
                fields = f"{job.replace('alpha=', 'alphaMS=')} {round_} {arm}"
                changed = int(round_ != "round=0")
                ms.append(f"fixed {fields} s0={changed} s1=0 live0=3 live1=0")
            elif row.startswith("fixed alphaPair="):
                _, job, pair, *_ = row.split()
                split = int(pair.startswith("pair=O"))
                ms.append(f"fixed {job.replace('alphaPair=', 'alphaMSPair=')} {pair} "
                          f"s0={split} s1=0 stable0={split} stable1=0")
        report = battle.fixed_receipt(ms, window, "alpha", samples=2)
        self.assertEqual(report["repeat_summary"]["G"]["hidden"], 4)
        self.assertEqual(report["repeat_summary"]["O"]["hidden"], 0)
        self.assertEqual(report["distances"]["OG"]["s0"], 1)
        for old, new in [("s0=1", "s0=0"), ("s1=0", "s1=921601"), ("stable0=1", "stable0=2"),
                         ("live0=3", "live0=0"), ("round=0 arm=H s0=0", "round=0 arm=H s0=1")]:
            with self.subTest(field=old), self.assertRaises(ValueError):
                battle.fixed_receipt([s.replace(old, new) for s in ms], window, "alpha", samples=2)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(rows, window, "alpha", samples=2)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(ms, window, "alpha", samples=1)

    def test_origin_distinguishes_prefix_evidence_from_an_unstable_pass(self):
        rows = []
        for line in recording("isolate"):
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                before = int(job == "3705")
                rows.append(f"fixed origin={job} products=4 pass=2 slot=0 width=1280 height=720 format=81 "
                            f"delta=3 draws=4 hit=3 before={before} after=2 vs=00000000000000ae "
                            "ps=0000000000000012 images=3 mips=2 bc=3 scene=1 unique=6 common=1 tested=0")
            rows.append(line)
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(rows, window, "origin")
        self.assertEqual([f["origin"]["adjacent_change"] for f in result["frames"]], [True, False])
        self.assertEqual([f["origin"]["matched_change"] for f in result["frames"]], [True, False])
        self.assertEqual(result["origin_summary"], dict(stable_jobs=0, unreproduced_jobs=0, varying_jobs=2,
                                                        adjacent_jobs=1, matched_jobs=1, unique_pixels=12,
                                                        matched_pixels=1))
        apart = battle.fixed_receipt([s.replace("common=1", "common=0") for s in rows], window, "origin")
        self.assertFalse(apart["frames"][0]["origin"]["matched_change"])
        probe = "fixed sampler=3675 slot=2 original=4 limited=0 originalCommon=1 limitedCommon=0 split=41"
        paired = []
        for line in rows:
            if line.startswith("fixed origin=3675"):
                paired.append(probe)
                line = line.replace("tested=0", "tested=4")
            paired.append(line)
        origin = battle.fixed_receipt(paired, window, "origin")["frames"][0]["origin"]
        self.assertEqual(origin["samplers"][0]["split"], 41)
        for old, new in [("tested=4", "tested=0"), ("slot=2", "slot=32"), ("limitedCommon=0", "limitedCommon=1"),
                         ("original=4", "original=5"), ("originalCommon=1", "originalCommon=2"),
                         ("split=41", "split=921601"), ("before=0", "before=1")]:
            with self.subTest(field=old), self.assertRaises(ValueError):
                battle.fixed_receipt([s.replace(old, new) for s in paired], window, "origin")
        with self.assertRaises(ValueError):
            battle.fixed_receipt([s for s in paired if s != probe], window, "origin")
        for old, new in [("scene=1", "scene=0"), ("unique=6", "unique=3"), ("unique=6", "unique=21"),
                         ("common=1", "common=7"), ("mips=2", "mips=4"), ("products=4", "products=0"), ("hit=3", "hit=5"),
                         ("pass=2", "pass=4"), ("slot=0", "slot=8"), ("delta=3", "delta=921601"),
                         ("before=1", "before=921601"), ("bc=3", "bc=8")]:
            with self.subTest(field=old), self.assertRaises(ValueError):
                battle.fixed_receipt([s.replace(old, new) for s in rows], window, "origin")
        with self.assertRaises(ValueError):
            battle.fixed_receipt(list(recording("isolate")), window, "origin")

    def test_origin_separates_stable_jobs_from_unreproduced_changes(self):
        rows = []
        for line in recording("isolate"):
            if line.startswith("fixed raw=3675"):
                line = line.replace("sceneRepeat=2", "sceneRepeat=0").replace("sceneLive=4", "sceneLive=0")
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                count = 0 if job == "3675" else 6
                rows.append(f"fixed origin={job} products={count} pass=0 slot=0 width=0 height=0 format=0 "
                            "delta=0 draws=0 hit=0 before=0 after=0 vs=0000000000000000 "
                            f"ps=0000000000000000 images=0 mips=0 bc=0 scene=0 unique={count} common=0 tested=0")
            rows.append(line)
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(rows, window, "origin")
        self.assertEqual(result["origin_summary"], dict(stable_jobs=1, unreproduced_jobs=1, varying_jobs=0,
                                                        adjacent_jobs=0, matched_jobs=0, unique_pixels=6,
                                                        matched_pixels=0))
        frames = result["frames"]
        self.assertEqual([f["origin"]["products"] for f in frames], [0, 6])
        self.assertFalse(any(f["origin"]["matched_change"] for f in frames))
        for key in ("slot", "width", "format", "height", "draws", "after", "common", "images", "unique"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                battle.fixed_receipt([s.replace(f" {key}=0", f" {key}=1") for s in rows], window, "origin")

    def test_clear_failure_does_not_count_as_success(self):
        lines = [f"fixed clear failure job=3675 index=1 arm=B plane={plane} mismatch=2 peak=14 "
                 "perArm=8 movingA=0 movingB=2 movingMismatch=1 stableSplit=0 stableVsLive=0"
                 for plane in ("output", "scene")]
        self.assertEqual(battle.clear_failure(lines)["scene"]["moving_mismatch"], 1)
        self.assertIsNone(battle.clear_failure(["fixed frame=1"]))
        with self.assertRaises(ValueError):
            battle.fixed_receipt(lines, [675, 30, 2, 2], "clear")
        for broken in [lines[:1], lines+lines, [lines[0], lines[1].replace("arm=B", "arm=A")],
                       [s.replace("movingMismatch=1", "movingMismatch=3") for s in lines]]:
            with self.assertRaises(ValueError):
                battle.clear_failure(broken)

    def test_clear_requires_native_samples_and_unpinned_scene(self):
        lines = []
        for line in recording():
            if line.startswith("fixed frame="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.extend((line, f"fixed planes={job} passes={2*n} samples={3*n}"))
                continue
            if line.startswith("fixed end="):
                lines.append(f"fixed clear={job} single={n} double={n} rawScene=9216000")
            lines.append(line.replace("variants=5", "variants=2"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "clear", samples=2)
        self.assertEqual(result["active"]["frames"], 1)
        self.assertEqual(sum(f["raw_scene_pixels"] for f in result["frames"]), result["verified_pixels"])
        with self.assertRaises(ValueError):
            battle.fixed_receipt(lines, window, "clear", samples=1)
        for src, dst in [("double=1", "double=2"), ("single=1 double=1", "single=2 double=0"),
                         ("rawScene=9216000", "rawScene=9215999"), ("sceneBindings=1", "sceneBindings=0"),
                         ("variants=2", "variants=1"), ("passes=3", "passes=1"),
                         ("passes=2", "passes=1"), ("samples=3", "samples=2"), ("samples=0", "samples=1")]:
            with self.subTest(field=src), self.assertRaises(ValueError):
                battle.fixed_receipt([s.replace(src, dst) for s in lines], window, "clear", samples=2)
        single = [s.replace("single=1 double=1", "single=2 double=0") for s in lines]
        self.assertEqual(battle.fixed_receipt(single, window, "clear")["active"]["frames"], 1)

    def test_grade_requires_matched_copy_pixels_and_scene(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed grade={job} copies={n} bytes={n*3686400} colorViews=3")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "grade")
        self.assertEqual(result["active"]["frames"], 1)
        self.assertEqual(result["frames"][0]["attachment_bytes"], 3686400)
        for old, new in (("copies=1", "copies=0"), ("bytes=3686400", "bytes=0"),
                         ("colorViews=3", "colorViews=2"), ("variants=1", "variants=0"),
                         ("sceneBindings=1", "sceneBindings=0")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "grade")

    def test_resolve_requires_two_passes_and_exactly_one_scene_image(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                lines.append(f"fixed resolve={job} fused=1 bytes=3686400 colorViews=3 across={int(job=='3675')}")
            lines.append(line.replace("variants=5", "variants=1").replace("variants=0", "variants=1"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "resolve", samples=2)
        self.assertEqual([f["across_commit"] for f in result["frames"]], [1, 0])
        tile = [line.replace("fixed resolve=", "fixed shadow=") for line in lines]
        with self.assertRaises(ValueError):
            battle.fixed_receipt(tile, window, "shadow", samples=2)
        tile = [line.replace("across=1", "across=0") for line in tile]
        result = battle.fixed_receipt(tile, window, "shadow", samples=2)
        self.assertEqual([f["attachment_bytes"] for f in result["frames"]], [3686400]*2)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(lines, window, "resolve")
        for old, new in (("fused=1", "fused=0"), ("bytes=3686400", "bytes=0"),
                         ("passes=3", "passes=1"), ("buffers=2", "buffers=1"),
                         ("sceneBindings=1", "sceneBindings=0"), ("variants=1", "variants=0")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "resolve", samples=2)

    def test_composite_requires_msaa_producer_and_two_outputs(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                lines.append(f"fixed composite={job} resolves=1 bytes=7372800 colorViews=3")
            lines.append(line.replace("variants=5", "variants=1").replace("variants=0", "variants=1"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "composite", samples=2)
        self.assertEqual(result["active"]["frames"], 2)
        self.assertEqual(result["frames"][0]["attachment_bytes"], 7372800)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(lines, window, "composite")
        for old, new in (("resolves=1", "resolves=0"), ("bytes=7372800", "bytes=3686400"),
                         ("dispatches=1", "dispatches=0"), ("colorViews=3", "colorViews=2"),
                         ("sceneBindings=1", "sceneBindings=0"), ("variants=1", "variants=0")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "composite", samples=2)

    def test_particle_depth_includes_stencil_and_requires_three_draws(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed particle-depth={job} joins={n} bytes={n*2995200} colorViews=3")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        r = battle.fixed_receipt(lines, window, "particle-depth")
        self.assertEqual(r["active"]["frames"], 1)
        for old, new in (("bytes=2995200", "bytes=2764800"), ("draws=5", "draws=2"),
                         ("joins=1", "joins=0"), ("colorViews=3", "colorViews=2")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "particle-depth")

    def test_particles_require_draws_and_both_colors_and_depth(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed particles={job} joins={n} bytes={n*2764800} colorViews=3 indexed={n} dual={n}")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        receipt = battle.fixed_receipt(lines, window, "particles")
        self.assertEqual([f["dual"] for f in receipt["frames"]], [1, 0])
        self.assertEqual(receipt["particle_passes"]["dual"]["frames"], 1)
        self.assertIsNone(receipt["particle_passes"]["fills_only"])
        both = "\n".join(lines).replace("dual=1", "dual=0").replace("variants=0", "variants=1")
        both = both.replace("joins=0 bytes=0", "joins=1 bytes=2764800")
        groups = battle.fixed_receipt(both.splitlines(), window, "particles")["particle_passes"]
        self.assertEqual(groups["single_only"]["frames"], 1)
        self.assertEqual(groups["fills_only"]["frames"], 1)
        self.assertIsNone(groups["dual"])
        for old, new in (("bytes=2764800", "bytes=1843200"), ("draws=5", "draws=2"),
                         ("indexed=1", "indexed=0"), ("indexed=1 dual=1", "indexed=0 dual=0"),
                         ("dual=0", "dual=1"), ("colorViews=3", "colorViews=2")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "particles")

    def test_fills_compare_both_targets(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed fills={job} joins={n} bytes={n*1843200} colorViews=3")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        self.assertEqual(battle.fixed_receipt(lines, window, "fills")["active"]["frames"], 1)
        for old, new in (("draws=5", "draws=1"),
                         ("joins=1", "joins=0"), ("bytes=1843200", "bytes=921600"), ("colorViews=3", "colorViews=1")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "fills")

    def test_exposure_requires_both_reductions_and_all_73_texels(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed exposure={job} joins={n} bytes={n*292} colorViews=3")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        self.assertEqual(battle.fixed_receipt(lines, window, "exposure")["active"]["frames"], 1)
        for old, new in (("passes=3", "passes=1"), ("draws=5", "draws=1"),
                         ("joins=1", "joins=0"), ("bytes=292", "bytes=288"), ("colorViews=3", "colorViews=1")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "exposure")

    def test_joined_output_requires_two_real_submissions(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed output={job} joins={n} bytes={n*3686400} colorViews=3")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        self.assertEqual(battle.fixed_receipt(lines, window, "output")["active"]["frames"], 1)
        for old, new in (("buffers=2", "buffers=1"), ("passes=3", "passes=1"), ("draws=5", "draws=1"),
                         ("joins=1", "joins=0"), ("bytes=3686400", "bytes=0"), ("colorViews=3", "colorViews=1")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "output")

    def test_direct_depth_checks_resolve_and_both_posts(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                n = int(job == "3675")
                lines.append(f"fixed depth={job} resolves={n} motion={n} linear={n} bytes={n*10368000} colorViews=3 samples={n} kept=0")
            lines.append(line.replace("variants=5", "variants=2"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "depth")
        self.assertEqual(result["active"]["frames"], 1)
        msaa = [line.replace("samples=1", "samples=2") for line in lines]
        self.assertEqual(battle.fixed_receipt(msaa, window, "depth", samples=2)["frames"][0]["source_samples"], 2)
        shared = [line.replace("kept=0", "kept=1") for line in msaa]
        with self.assertRaises(ValueError):
            battle.fixed_receipt(shared, window, "depth", samples=2)
        shared = [line.replace("dispatches=1", "dispatches=2") for line in shared]
        self.assertEqual(battle.fixed_receipt(shared, window, "depth", samples=2)["frames"][0]["kept_depth"], 1)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(lines, window, "depth", samples=2)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(msaa, window, "depth")
        self.assertEqual(result["frames"][0]["attachment_bytes"], 10368000)
        self.assertEqual(result["frames"][1]["resolves"], 0)
        control = [line.replace("arm=B", "arm=A") for line in lines]
        aa = battle.fixed_receipt(control, window, "depth-aa")
        self.assertEqual(aa["verified_pixels"], 20*921600)
        self.assertNotIn("all_frames", aa)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(lines, window, "depth-aa")
        with self.assertRaises(ValueError):
            battle.fixed_receipt(control, window, "depth")
        for old, new in [("depth=3675", "depth=3705"), ("variants=2", "variants=1"),
                         ("colorViews=3", "colorViews=2"),
                         ("resolves=1", "resolves=0"), ("resolves=1", "resolves=2"),
                         ("bytes=10368000", "bytes=2073600"), ("motion=1", "motion=0"),
                         ("linear=1", "linear=0"), ("sceneBindings=1", "sceneBindings=0")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "depth")

    def test_projection_needs_two_complete_planes_and_a_draw_on_each_side(self):
        window = [675, 30, 2, 2]
        def tape(n, samples=1, views=0):
            for line in recording():
                if line.startswith("fixed end="):
                    job = line.split()[1].split("=")[1]
                    joins = n if job == "3675" else 0
                    yield f"fixed projection={job} joins={joins} prefix={joins} samples={samples} bytes={joins*(2048*2048*5+samples*1280*720*4)} colorViews={views}"
                yield line.replace("variants=5", f"variants={n}")
        result = battle.fixed_receipt(tape(2, 2, 3), window, "projection-post", samples=2)
        self.assertEqual(result["active"]["frames"], 1)
        self.assertEqual(result["frames"][0]["attachment_bytes"], 56688640)
        self.assertEqual(battle.fixed_receipt(tape(2), window, "projection")["active"]["frames"], 1)
        for bad in (tape(2, 1, 3), tape(2, 2, 0)):
            with self.assertRaises(ValueError):
                battle.fixed_receipt(bad, window, "projection-post", samples=2)
        self.assertEqual(result["control"]["frames"], 1)
        with self.assertRaisesRegex(ValueError, "no projection"):
            battle.fixed_receipt(tape(0), window, "projection")
        for old, new in [("bytes=49315840", "bytes=41943040"), ("joins=2", "joins=1"),
                         ("prefix=2", "prefix=1"), ("prefix=2", "prefix=4"),
                         ("projection=3675", "projection=3705"), ("sceneBindings=1", "sceneBindings=0")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(tape(2)).replace(old, new, 1).splitlines(), window, "projection")

    def test_motion_checks_all_three_planes(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                job = line.split()[1].split("=")[1]
                joins = int(job == "3675")
                lines.append(f"fixed motion={job} joins={joins} bytes={joins*640*360*9} inputs=0,{joins},0")
            lines.append(line.replace("variants=5", "variants=1"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "motion")
        self.assertEqual(result["active"]["frames"], 1)
        self.assertEqual(result["frames"][0]["attachment_bytes"], 2073600)
        self.assertEqual(result["frames"][0]["motion_inputs"], [0, 1, 0])
        self.assertEqual(result["control"]["frames"], 1)
        for old, new in [("motion=3675", "motion=3705"), ("variants=1", "variants=0"),
                         ("joins=1", "joins=0"), ("bytes=2073600", "bytes=1843200"),
                         ("inputs=0,1,0", "inputs=1,1,0"),
                         ("sceneBindings=1", "sceneBindings=0"), ("draws=5", "draws=1")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "motion")

    def test_load_change_receipts(self):
        lines = []
        for line in recording():
            if line.startswith("fixed end="):
                lines.append(line.split()[1].replace("end=", "fixed loads=") + " fill=1 motion=0 depth=1 output=1 composite=0 rays=0 filters=0 checked=100")
            lines.append(line.replace("variants=5", "variants=3").replace("variants=0", "variants=3"))
        window = [675, 30, 2, 2]
        result = battle.fixed_receipt(lines, window, "loads")
        self.assertEqual(result["active"]["frames"], 2)
        self.assertEqual(result["frames"][0]["loads"]["depth"], 1)
        movie = [line.replace("variants=3", "variants=0").replace("sceneBindings=1", "sceneBindings=0")
                 .replace("fill=1", "fill=0").replace("depth=1", "depth=0").replace("output=1", "output=0")
                 .replace("checked=100", "checked=0") if "3705" in line else line for line in lines]
        mixed = battle.fixed_receipt(movie, window, "loads")
        self.assertEqual(mixed["frames"][1]["scene_bindings"], 0)
        self.assertEqual(mixed["control"]["frames"], 1)
        with self.assertRaises(ValueError):
            battle.fixed_receipt([line.replace("sceneBindings=1", "sceneBindings=0") for line in lines], window, "loads")
        with self.assertRaises(ValueError):
            battle.fixed_receipt([line.replace("equal=921600", "equal=921599") if "3705" in line else line
                                  for line in movie], window, "loads")
        for old, new in [("motion=0", "motion=1"), ("variants=3", "variants=2"), ("passes=3", "passes=2"),
                         ("checked=100", "checked=0"), ("output=1", "output=0"), ("loads=3675", "loads=3705")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(lines).replace(old, new, 1).splitlines(), window, "loads")

    def test_order_controls_and_excluded_warmups(self):
        r = battle.fixed_receipt(recording(), [675, 30, 2, 2])
        self.assertEqual(r["verified_pixels"], 20 * 921600)
        self.assertEqual(r["active"]["timed_per_arm"], 4)
        self.assertEqual(r["active"]["time_reduction_pct"], 10)
        self.assertAlmostEqual(r["active"]["gpu_rate_delta_pct"], 100/9)
        self.assertEqual(r["control"]["saved_ms"], 0)
        self.assertEqual(r["all_frames"]["saved_ms"], 0.5)
        self.assertEqual(r["all_frames"]["faster_frames"], 1)

    def test_graph_requires_ordered_and_reproducible_controls(self):
        window = [675, 30, 2, 2]
        rows = list(recording("graph"))
        result = battle.fixed_receipt(rows, window, "graph")
        self.assertEqual(result["order"], "ABABBABAAB")
        self.assertEqual(result["verified_pixels"], 20 * 921600)
        self.assertEqual([f["restored_state"] for f in result["frames"]], [7, 7])
        self.assertEqual([f["split_tables"] for f in result["frames"]], [1, 1])
        for old, new in [("state=7", "state=0"), ("state=7", "state=6"), ("state=7", "state=11"),
                         ("tables=1", "tables=13"), ("tables=0", "tables=1"),
                         ("graph=3675 index=2", "graph=3675 index=1"), ("graph=3675", "graph=3705")]:
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                battle.fixed_receipt("\n".join(rows).replace(old, new, 1).splitlines(), window, "graph")
        with self.assertRaises(ValueError):
            battle.fixed_receipt(recording("verify"), window, "graph")

    def test_only_raw_repeats_can_differ(self):
        window = [675, 30, 2, 2]
        r = battle.fixed_receipt(recording("isolate"), window, "isolate")
        self.assertEqual(r["verified_pixels"], 10 * 921600)
        self.assertEqual((r["raw_repeats"], r["changed_repeats"], r["changed_pixels"]), (8, 8, 8))
        self.assertEqual((r["scene_changed_repeats"], r["scene_changed_pixels"]), (8, 16))
        self.assertEqual((r["live_pixels_different"], r["scene_live_pixels_different"]), (30, 40))
        output_only = battle.fixed_receipt((line.replace("sceneRepeat=2", "sceneRepeat=0")
                                            .replace("sceneLive=4", "sceneLive=0")
                                            for line in recording("isolate")), window, "isolate")
        self.assertEqual((output_only["output_only_live"], output_only["output_only_repeats"]), (10, 8))
        a = battle.fixed_receipt(recording("verify"), window, "verify")
        self.assertEqual(a["verified_pixels"], 20 * 921600)
        for old, new in [("sceneBindings=1", "sceneBindings=0"), ("repeat=0", "repeat=1"), ("variants=0", "variants=5"),
                         ("sceneRepeat=2", "sceneRepeat=9"), ("repeat=1", "repeat=7"),
                         ("sceneRepeat=0", "sceneRepeat=1"), ("sceneLive=4", "sceneLive=921601"),
                         ("sceneLive=4", ""), ("live=3", "live=921601"), ("equal=921600", "equal=921599")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                lines = "\n".join(recording("isolate")).replace(old, new, 1)
                battle.fixed_receipt(lines.splitlines(), window, "isolate")
        with self.assertRaises(ValueError):
            battle.fixed_receipt(recording("isolate"), window)
        with self.assertRaises(ValueError):
            battle.fixed_receipt(recording(), window, "verify")

    def test_reject_partial_frames_instead_of_cherry_picking(self):
        rows = list(recording())
        bad = [rows[:-1], rows + rows[-1:], rows[1:], rows[:2] + rows[1:],
               rows[:6] + rows[7:], rows + ["fixed mismatch"]]
        for old, new in [("directMatch=1", "directMatch=0"), ("variants=5", "variants=4"),
                         ("equal=921600", "equal=921599"), ("arm=B", "arm=A"),
                         ("ms=10.", "ms=0."), ("buffers=2", "buffers=0"),
                         ("index=7", "index=8"), ("frame=3675", "frame=3674")]:
            bad.append("\n".join(rows).replace(old, new, 1).splitlines())
        for i, lines in enumerate(bad):
            with self.subTest(case=i), self.assertRaises(ValueError):
                battle.fixed_receipt(lines, [675, 30, 2, 2])

    def test_pair_identity_and_isolation(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            binary = root / "test"
            binary.write_bytes(b"G3_FIXED_REPLAY")
            a, b = root/"a", root/"b"
            for f in a, b:
                f.write_bytes(f.name.encode())
                pins = dict(native=b"n", programs=b"p", functions=123, display=b"d", library=f.name,
                            shader_image_sha256=hashlib.sha256(f.read_bytes()).digest())
                f.with_suffix(".plist").write_bytes(plistlib.dumps(pins))
            args = (binary, a, a.with_suffix(".plist"), [b, b.with_suffix(".plist")], [675, 30, 2, 2])
            env = battle.fixed_environment(*args)
            self.assertEqual(env["G3_FIXED_REPLAY"], "675:30:2:2")
            self.assertEqual(env["DM_NVN_SUB_MERGE"], "0")
            self.assertNotIn("DM_NVN_GPUPROF", env)
            b.write_bytes(b"modified")
            with self.assertRaisesRegex(ValueError, "hash mismatch"):
                battle.fixed_environment(*args)
            pins["native"] = b"different"
            b.with_suffix(".plist").write_bytes(plistlib.dumps(pins))
            with self.assertRaisesRegex(ValueError, "native"):
                battle.fixed_environment(*args)

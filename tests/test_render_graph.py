# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import tempfile
import unittest

from mac_battle import battle_graph_window, graph_readbacks, graph_samples, render_graph_receipt, video_graph_receipt

TESTS = Path(__file__).resolve().parent


class RenderGraph(unittest.TestCase):
    def test_dependencies_and_handoffs(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "render-graph"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                            "-I", TESTS.parent / "packaging/ios", TESTS / "render_graph.c",
                            "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=10)

    def test_readback_requires_all_three_kinds(self):
        rows = ["Metal 4 guest readback: slot=0 pixels=921600 BGRA=0",
                "Metal 4 texture readback: slot=1 pixels=921600 red range 12..249",
                "Metal 4 MSAA readback depth=1 stencil=255", "Metal 4 MSAA readback depth=1 stencil=255"]
        self.assertEqual(graph_readbacks(rows)["depth_checks"], 2)
        for lines in (rows[1:], rows[:1]+rows[2:], rows[:-1], rows+rows[:1], rows+rows[1:2],
                      [rows[0], rows[1].replace("249", "24"), *rows[2:]], rows[:-1]+[rows[-1].replace("255", "0")]):
            with self.assertRaises(ValueError):
                graph_readbacks(lines)

    def test_host_samples_are_confirmed(self):
        line = "G3 guest 2x surfaces use 2 host samples"
        self.assertEqual(graph_samples([line], 2), 2)
        for rows in ([], [line, line], [line.replace("use 2", "use 1")]):
            with self.assertRaises(ValueError):
                graph_samples(rows, 2)

    def test_battle_trigger(self):
        line = "battle graph anchor=2210 first=2885 last=2890"
        self.assertEqual(battle_graph_window(["unrelated", line]), (2210, 2885))
        for lines in ([], [line, line], [line[:-1]], [line.replace("2885", "2884")],
                      ["battle graph anchor=1899 first=2574 last=2579"]):
            with self.assertRaises(ValueError):
                battle_graph_window(lines)

    def test_video_publication_and_feedback(self):
        ring = ("video-graph mode=2 published=60 blank=1 blit=0 gamma=59 native=60 ring=60 "
                "reused_commands=0 rebound_sets=4")
        single = ring.replace("ring=60", "ring=0").replace("commands=0", "commands=59")
        observe = ring.replace("mode=2", "mode=1").replace("native=60", "native=0").replace("sets=4", "sets=0")
        nxt = ring.replace("60", "120").replace("59", "119")
        self.assertEqual(video_graph_receipt([ring.replace("mode=2", "mode=3")], "strict")["native"], 60)
        self.assertEqual(video_graph_receipt([ring, nxt], "mixed")["published"], 120)
        self.assertEqual(video_graph_receipt([single], "mixed")["reused_commands"], 59)
        self.assertFalse(video_graph_receipt([observe], "observe")["native"])
        for rows in ([], [observe], [nxt], [ring, ring], [single, nxt], [ring+" extra=0"],
                     [ring.replace("blank=1", "blank=0")], [ring.replace("sets=4", "sets=59")],
                     [single.replace("commands=59", "commands=60")], [ring, nxt.replace("sets=4", "sets=3")]):
            with self.assertRaises(ValueError):
                video_graph_receipt(rows, "mixed")

    def test_display_graph_follows_both_inputs_and_positive_callbacks(self):
        from mac_battle import display_graph_receipt, presentation_statistics
        lines = []
        for n in range(1, 61):
            lines += [f"[graph-source] {n} {n+80} 2 {n+3} 1 {int(n==1)} 1 {1+n%2}",
                      f"[graph-flip] {n} {n+100} 2 {n}",
                      f"VideoOut guest-eop job={n+100} slot=2 writerSlot=2 write={n} directMatch=1"]
        lines += ["[graph-reset] 81 768 496 1536 992",
                  "[graph-flow] 131 0 0 1", "[graph-flow] 132 0 0 0", "[graph-flow] 133 132 131 0"]
        lines += ["Mac presentation at 55: 2.010 picture=133 previous=132 history=131 spatial=1",
                  "Mac presentation at 55: 2.000 picture=132 previous=0 history=0 spatial=1",
                  "Mac presentation at 56: 0.000 picture=133 previous=0 history=0 spatial=1",
                  "Mac presentation at 57: 2.030 picture=133 previous=0 history=0 spatial=1"]
        receipt = display_graph_receipt(lines, {60}, "hybrid", True)
        self.assertEqual((receipt["direct_pairs"], receipt["direct_originals"], receipt["unconfirmed"]), (1, 2, 1))
        self.assertEqual((receipt["continued_history"], receipt["depth"], receipt["hybrid"]), (2, 2, 2))
        self.assertEqual((receipt["direct_history"], receipt["older"], receipt["spatial"]), (1, 1, 3))
        self.assertEqual((receipt["depth_bound"], receipt["color_bound"]), (2, 1))
        self.assertEqual((receipt["published_depth_bound"], receipt["published_color_bound"]), (60, 30))
        self.assertEqual(presentation_statistics(lines, {60})["confirmed"], 3)
        for i, value in [(-4, "Mac presentation at 55: 2.010 picture=133 previous=131 history=130 spatial=1"),
                         (-4, "Mac presentation at 55: 2.010 picture=133 previous=0 history=0 spatial=1"),
                         (-4, "Mac presentation at 55: 0.000 picture=133 previous=132 history=131 spatial=1"),
                         (-3, "Mac presentation at 55: 2.000 picture=999 previous=0 history=0 spatial=1"),
                         (-3, "Mac presentation at 55: 2.000"),
                         (0, "[graph-source] 1 81 2 4 1 0 1 1"),
                         (3, "[graph-source] 2 82 2 6 1 0 1 1"),
                         (0, "[graph-source] 1 81 2 4 0 1 1 1"),
                         (0, "[graph-source] 1 81 2 4 1 1 1 3"),
                         (4, "[graph-flip] 2 102 1 2"),
                         (-4, lines[-4].replace("history=131", "history=130")),
                         (-4, lines[-4].replace("spatial=1", "spatial=0")),
                         (-3, lines[-3].replace("history=0", "history=131")),
                         (152, lines[152].replace("directMatch=1", "directMatch=0")),
                         (3, lines[0]), (-3, lines[-4])]:
            bad = lines.copy()
            bad[i] = value
            with self.subTest(value=value), self.assertRaises(ValueError):
                display_graph_receipt(bad, {60}, "hybrid", True)
        # A second, valid presentation cannot hide a missing writer.
        with self.assertRaises(ValueError):
            display_graph_receipt(lines + ["Mac presentation at 58: 2.050 picture=134 previous=0 history=0 spatial=1"]
                                  + [lines[161]], {60}, "hybrid", True)
        for mode, generate in (("temporal", True), ("spatial", True), ("hybrid", False)):
            with self.assertRaises(ValueError):
                display_graph_receipt(lines, {60}, mode, generate)

    def test_display_link_clock_uses_actual_publications_and_confirmed_endpoints(self):
        from mac_battle import link_clock_receipt
        # First source is 50 ms before tick 10, the next lands two ticks later.
        r = 1/60
        plans = {51: (10-.05, 10-r, .05, 0., 10., 0, 0),
                 52: (10+2*r-.05, 10+r, .05, 10., 10+2*r, 1, 1)}
        flows = {51: (0, 0, 1), 52: (51, 51, 0)}
        callbacks = [(9, 10., 51, 0, 0, 0), (11, 10+2*r, 52, 0, 0, 0),
                     (10, 10+r, 52, 51, 51, 0)]
        receipt = link_clock_receipt(plans, flows, callbacks, 10, 11)
        self.assertEqual((receipt["originals"], receipt["encoded"], receipt["shown"]), (1, 1, 1))
        self.assertAlmostEqual(receipt["publish_to_present_median_ms"], 50)
        # A generated frame can be in the window even if the original's
        # feedback arrived later. It still requires both positive timestamps.
        for rows in (callbacks[1:], callbacks[::2], callbacks+[callbacks[-1]],
                     callbacks[:2]+[(10, 10., 52, 51, 51, 0)],
                     [callbacks[0], (11, 0., 52, 0, 0, 0), callbacks[-1]]):
            with self.assertRaises(ValueError):
                link_clock_receipt(plans, flows, rows, 10, 10)
        for index, value in ((0, 10-r-.05), (1, 10.01), (2, float("nan")), (3, 10+r),
                             (4, 10.), (5, 0), (6, 0)):
            bad = list(plans[52])
            bad[index] = value
            with self.subTest(field=index), self.assertRaises(ValueError):
                link_clock_receipt({51: plans[51], 52: bad}, flows, callbacks, 9, 11)

    def test_slots_resume_only_readable_originals_in_order(self):
        from mac_battle import display_graph_receipt

        def trace(count):
            end = 19+count
            rows = ["[graph-reset] 1 960 620 1672 1080"]
            for n in range(1, 61):
                rows += [f"[graph-source] {n} {n} 2 {n} 1 {int(n==1)} 0 1",
                         f"[graph-flip] {n} {n+100} 2 {n}",
                         f"VideoOut guest-eop job={n+100} slot=2 writerSlot=2 write={n} directMatch=1"]
                if 20 <= n <= end:
                    rows.append(f"[graph-pending] {n} {min(2, n-19)} {n}.001")
                    if n < end:
                        continue
                    rows.append(f"[graph-release-slots] {end} {count} 3")
                    if count == 3:
                        rows.append("[graph-busy] 20")
                for p in range(max(20, end-1) if n == end else n, n+1):
                    earlier = p < n
                    rows.append(f"[graph-input] {p} {int(p==1)} {p}.001 {n}.0{2 if earlier else 4} {n}.0{3 if earlier else 5}")
                    if n == end:
                        rows.append(f"[graph-resume] {p} {n} 1")
                    reset = p == 1 or (p == 21 and count == 3)
                    prev = 0 if reset else p-1
                    rows.append(f"[graph-flow] {p} {prev} {prev} {int(reset)}")
                    rows.append(f"Mac presentation at {n}: {n}.{3 if earlier else 7} picture={p} previous=0 history=0 spatial=0")
                    if prev:
                        rows.append(f"Mac presentation at {n}: {n}.{2 if earlier else 6} picture={p} previous={prev} history={prev} spatial=0")
            return rows

        def check(rows, count):
            return display_graph_receipt(rows, {60}, "temporal", True, publication=True, pressure=(20, count))

        for count in (1, 2, 3):
            result = check(trace(count), count)
            self.assertEqual((result["all_pending"], result["all_resumed"]), (count, min(count, 2)))
            self.assertEqual(result["slot_pressure"]["evicted"], [20] if count == 3 else [])
            self.assertEqual(result["original_gaps"], int(count == 3))
        # The game can resume a full 60 Hz cadence without ending the
        # display-link session. Original-only jobs then have no flow pass.
        linked = []
        for line in trace(2):
            if line.startswith("[graph-flow] 59 "):
                linked += ["framegen source=60 target=60 hz=60 mode=display flow=1672x1080",
                           "[graph-link] 59 59.001 59.051 0.05 0 59.051 0 0", "[graph-flow] 59 0 0 1"]
            elif line.startswith("[graph-flow] 60 "):
                linked.append("[graph-link-original] 60 60.001")
            elif not line.startswith(("Mac presentation at 60: 60.6 ", "Mac presentation at 59: 59.6 ")):
                linked.append(line)
        summary = check(linked, 2)
        self.assertEqual(summary["link_direct_inputs"], 1)
        self.assertEqual(summary["link_clock"]["originals"], 1)
        for a, b in (("[graph-link-original] 60 60.001", ""), ("60 60.001", "60 60.002"),
                     ("[graph-link] 59 59.001", "[graph-link] 59 59.002"),
                     ("source=60 target=60", "source=60 target=120")):
            with self.subTest(a=a), self.assertRaises(ValueError):
                check([row.replace(a, b) for row in linked], 2)
        rows = trace(2)
        release = rows.pop(rows.index("[graph-release-slots] 21 2 3"))
        for bad in ([release]+rows, rows+[release]):
            with self.assertRaisesRegex(ValueError, "slot release|before release"):
                check(bad, 2)
        for old, new in (("[graph-release-slots] 22 3 3", "[graph-release-slots] 22 3 2"),
                         ("[graph-pending] 21 2", "[graph-pending] 21 1"),
                         ("[graph-pending] 22 2 22.001", "[graph-pending] 22 2 22.011"),
                         ("[graph-busy] 20", ""),
                         ("[graph-flow] 21 0 0 1", "[graph-flow] 21 20 20 0"),
                         ("[graph-resume] 21 22 1", "[graph-resume] 21 23 1"),
                         ("[graph-resume] 22 22 1", ""),
                         ("22.3 picture=21", "22.8 picture=21"),
                         ("22.6 picture=22", "22.1 picture=22")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                check([s.replace(old, new) for s in trace(3)], 3)

    def test_scene_switch_timings_use_reset_picture_and_scene(self):
        from mac_battle import scene_switch_timings
        lines, changes = [], []
        for i, w in enumerate((1280, 960), 1):
            p, scene = i*20, i*20+7
            changes.append(dict(picture=p, source=[w, 640], target=[1672, 1080], reseeded=True))
            lines += [f"[graph-migrate] {w} 640 {i}.000 {i}.001 {i}.003 {i}.004 {i}.005",
                      f"[graph-scaler] {scene} {w} 640 1672 1080 1 {i}.006 {i}.007 {i}.012 {i}.013",
                      f"[graph-source] {p} {p} 1 {scene} 1 1 0 1",
                      f"[graph-copy] {p} {i}.014 {i}.019 {i}.020",
                      f"Mac presentation at {p+5}: {i}.050 picture={p} previous=0 history=0 spatial=0",
                      f"Mac presentation at {p+4}: {i}.008 picture={p-1} previous={p-2} history={p-3} spatial=0",
                      f"Mac presentation at {p}: {i-1}.950 picture={p-2} previous=0 history=0 spatial=0",
                      "framegen source=30 target=60 hz=60 mode=pairs flow=1672x1080",
                      f"[graph-flow] {p} 0 0 1",
                      f"[graph-restart] {p} {i}.056",
                      f"[graph-phase] {p} {i}.022 {i}.021 {i}.040 0.016667 0.033333"]
        rows = scene_switch_timings(lines, changes)
        # Two startup publications can legitimately reuse the same scene
        # number. Neither may consume the later switch's scaler timestamps.
        opening = []
        for p in (3, 5):
            opening += [f"[graph-scaler] 27 960 620 1672 1080 0 0.{p}01 0.{p}02 0.{p}03 0.{p}04",
                        f"[graph-source] {p} {p} 1 27 0 1 0 0",
                        f"[graph-copy] {p} 0.{p}05 0.{p}06 0.{p}07"]
        self.assertEqual(scene_switch_timings(opening+lines, changes), rows)
        for bad in (opening[:1]+opening, opening[:-1], opening[:3]*2,
                    [opening[0].replace("27 ", "26 ")]+opening[1:],
                    [opening[0], opening[1].replace("0 1 0 0", "0 0 0 0")]+opening[2:]):
            with self.assertRaises(ValueError):
                scene_switch_timings(bad+lines, changes)
        self.assertEqual([r["picture"] for r in rows], [20, 40])
        self.assertAlmostEqual(rows[0]["prior_present_gap_ms"], 42)
        self.assertAlmostEqual(rows[0]["deadline_lead_ms"], 18)
        self.assertEqual(rows[0]["mode"], "pairs")
        display = [s.replace("source=30 target=60 hz=60 mode=pairs", "source=60 target=120 hz=120 mode=display")
                   for s in lines if not s.startswith(("[graph-phase]", "[graph-restart]"))]
        linked = [dict(c, reseeded=False) for c in changes]
        link_rows = scene_switch_timings(display, linked)
        self.assertEqual(link_rows[1]["mode"], "display")
        self.assertNotIn("deadline_lead_ms", link_rows[0])
        with self.assertRaisesRegex(ValueError, "paired schedule"):
            scene_switch_timings(display + lines[-1:], linked)
        with self.assertRaisesRegex(ValueError, "missing reset session"):
            scene_switch_timings(display[:-1], linked)
        self.assertAlmostEqual(rows[0]["target_advance_ms"], 16)
        with self.assertRaisesRegex(ValueError, "full-interval"):
            scene_switch_timings(lines[:-2]+lines[-1:], changes)
        self.assertAlmostEqual(rows[0]["decision_to_present_ms"], 28)
        with self.assertRaisesRegex(ValueError, "missing reset schedule"):
            scene_switch_timings(lines[:-1], changes)
        with self.assertRaisesRegex(ValueError, "invalid reset schedule"):
            scene_switch_timings(lines[:-1]+[lines[-1].replace("2.040", "2.021")], changes)
        with self.assertRaisesRegex(ValueError, "reset delay"):
            scene_switch_timings(lines, changes, True)
        delayed = [line.replace(".020", ".170").replace(".050", ".230").replace(".056", ".210")
                   .replace(".022", ".172").replace(".040", ".190") for line in lines]
        delayed += [f"[graph-delay-reset] {i*20} {i}.019 {i}.169" for i in (1,2)]
        self.assertAlmostEqual(scene_switch_timings(delayed, changes, True)[0]["injected_ms"], 150)
        with self.assertRaisesRegex(ValueError, "missed deadline"):
            scene_switch_timings(delayed[:-1]+[delayed[-1].replace("2.169", "2.050")], changes, True)
        self.assertAlmostEqual(rows[0]["peak_present_gap_ms"], 58)
        self.assertAlmostEqual(rows[0]["peak_original_gap_ms"], 100)
        self.assertEqual(rows[0]["intervening_originals"], 0)
        with self.assertRaisesRegex(ValueError, "pre-switch"):
            scene_switch_timings(lines[:6]+lines[7:], changes)
        self.assertAlmostEqual(rows[0]["prepare_to_migration_ms"], 1)
        self.assertAlmostEqual(rows[1]["prepare_to_present_ms"], 50)
        self.assertAlmostEqual(rows[1]["drain_ms"], 1)
        self.assertAlmostEqual(rows[1]["replace_scaler_ms"], 5)
        for broken in (lines[1:], lines+[lines[1]], lines[:2]+lines[3:], lines[:4]+lines[5:],
                       [lines[0].replace("1.003", "nan")]+lines[1:],
                       [lines[0].replace("1.003", "1.009")]+lines[1:],
                       [lines[0], lines[1].replace("1080 1 ", "1080 0 ")]+lines[2:],
                       [lines[0], lines[1].replace("1280", "960")]+lines[2:]):
            with self.assertRaises(ValueError):
                scene_switch_timings(broken, changes)

    def test_switching_scene_cuts_both_flow_inputs_even_outside_the_window(self):
        from mac_battle import display_graph_receipt
        lines = ["iOS VideoOut: 3 render targets 1280x828, pitch 1280, format 0x80000000, tiling 0",
                 "[graph-reseed] 21"]
        for n in range(1, 61):
            reset = int(n in (1, 21, 41))
            w, h = (1280, 828) if 21 <= n < 41 else (960, 620)
            if reset:
                if n > 1:
                    lines += [f"Play scene-size={720 if n == 21 else 540}p limit={w}x{h} dynamic=0",
                              f"Metal 4 scene {w}x{h} logical 1280x828 migrated=17"]
                lines.append(f"[graph-reset] {n} {w} {h} 1672 1080")
            prev = n-1 if not reset else 0
            history = prev if n in (2, 22, 42) or reset else n-2
            lines += [f"[graph-source] {n} {n} 2 {n} 1 {reset} 0 1",
                      f"[graph-flip] {n} {n+100} 2 {n}",
                      f"VideoOut guest-eop job={n+100} slot=2 writerSlot=2 write={n} directMatch=1",
                      f"[graph-flow] {n} {prev} {history} {reset}",
                      f"Mac presentation at {n}: {n}.030 picture={n} previous=0 history=0 spatial=0"]
            if prev:
                lines.append(f"Mac presentation at {n}: {n}.010 picture={n} previous={prev} history={history} spatial=0")

        def verify(rows):
            return display_graph_receipt(rows, {60}, "temporal", True, (540, 720))

        # Suppress eight notifications across a real history boundary.
        # Callbacks arrive out of order. Their display timestamps must still
        # bracket each intermediate frame with two different originals.
        notices = [f"[graph-defer] {n}" for n in range(18, 26)]
        inputs = [f"[graph-input] {n} {int(n==21)} {n}.001 {n}.002 {n}.003" for n in range(18, 27)]

        def published(traces):
            return display_graph_receipt(lines+traces, {60}, "temporal", True, (540, 720), 18, 8, True)
        def stall_test(traces):
            return display_graph_receipt(lines+traces, {60}, "temporal", True, (540, 720),
                                         publication=True, stall=(17, 360))
        pause = "[graph-stall] 17 26 17.99 26.04"
        receipt = stall_test(inputs+[pause])["main_stall"]
        self.assertEqual((receipt["captured"], receipt["originals_during"], receipt["pairs_during"]), (9, 9, 7))
        with self.assertRaisesRegex(ValueError, "duplicate or premature"):
            stall_test(inputs+[pause, "Mac presentation at 20: 20.030 picture=20 previous=0 history=0 spatial=0"])
        for a, b in (("19.010 picture=19", "19.040 picture=19"), ("19.030 picture=19", "21.030 picture=19")):
            with self.assertRaisesRegex(ValueError, "stalled"):
                display_graph_receipt([s.replace(a, b) for s in lines]+inputs+[pause], {60}, "temporal",
                                      True, (540, 720), publication=True, stall=(17, 360))
        for bad in (inputs, inputs+[pause]*2, inputs[1:]+[pause], inputs+[pause.replace("17.99", "18.02")],
                    inputs+[pause.replace("26.04", "18.01")], inputs+[pause.replace("17.99", "nan")]):
            with self.assertRaises(ValueError):
                stall_test(bad)
        proof = published(notices+inputs)
        self.assertEqual((proof["deferred_count"], proof["publication_originals"]), (8, 9))
        self.assertEqual(proof["publication_capture_us"], {"median": 1000, "p95": 1000, "maximum": 1000})
        self.assertEqual(proof["publication_without_flow"], 0)
        with self.assertRaisesRegex(ValueError, "no displayed originals"):
            display_graph_receipt(lines, {60}, "temporal", True, (540, 720), publication=True)
        for bad in (notices[1:]+inputs, notices+inputs[1:], notices+inputs[:-1], notices+inputs*2,
                    notices+inputs[::-1], notices+inputs+["[graph-busy] 24"],
                    notices+[s.replace("21 1 ", "21 0 ") for s in inputs],
                    notices+[s.replace("21.001", "nan") for s in inputs],
                    notices+[s.replace("21.003", "21.000") for s in inputs]):
            with self.assertRaises(ValueError):
                published(bad)
        for early_or_late in ("21.029", "21.030", "22.030", "22.031"):
            with self.assertRaisesRegex(ValueError, "out-of-order post-switch"):
                verify([s.replace("22.010 picture=22", early_or_late+" picture=22") for s in lines])
        with self.assertRaisesRegex(ValueError, "duplicate reset"):
            verify(lines+["Mac presentation at 21: 21.050 picture=21 previous=0 history=0 spatial=0"])
        proof = verify(lines)
        self.assertEqual([s["picture"] for s in proof["transitions"]], [21, 41])
        self.assertEqual([s["reseeded"] for s in proof["transitions"]], [True, False])
        self.assertEqual(proof["transitions"][0]["logical"], [1280, 828])
        self.assertEqual(proof["original_gaps"], 0)
        defer = "[graph-defer] 21"
        recovered = "[graph-recover] 20 21 22 1 1.000 1.035"

        def replay(extra):
            return display_graph_receipt(lines+extra, {60}, "temporal", True, (540, 720), 21)
        self.assertEqual(replay([defer, recovered])["recovered_originals"], 1)
        with self.assertRaisesRegex(ValueError, "out-of-order"):
            late = [s.replace("21.030 picture=21 ", "22.020 picture=21 ") for s in lines]
            display_graph_receipt(late+[defer, recovered], {60}, "temporal", True, (540, 720), 21)
        with self.assertRaisesRegex(ValueError, "duplicate deferred"):
            replay([defer, recovered, "Mac presentation at 23: 2.000 picture=21 previous=0 history=0 spatial=0"])
        for extra in ([defer], [recovered], [defer, recovered, recovered],
                      [defer, recovered.replace("1.000", "nan")],
                      [defer, recovered.replace("1.035", "0.99")],
                      [defer, recovered.replace("22 1", "22 0")],
                      [defer, recovered.replace("20 21", "19 21")],
                      [defer, recovered.replace("21 22", "21 23")],
                      [defer, recovered, "[graph-gap] 20 22 1 1"]):
            with self.assertRaises(ValueError):
                replay(extra)
        lost = [line for line in lines if not line.startswith("Mac presentation at 13:")]
        gap = verify(lost)
        self.assertEqual((gap["original_gaps"], gap["gaps_with_flow"]), (1, 1))
        crowded = [s for s in lines if not s.startswith(("[graph-flow] 20 ", "Mac presentation at 20:"))]
        self.assertEqual(verify(crowded+["[graph-gap] 19 21 1 1"])["recovery_misses"], [20])
        with self.assertRaisesRegex(ValueError, "invalid capture gap"):
            verify(crowded+["[graph-gap] 19 21 1 2"])
        skipped = verify(crowded+["[graph-busy] 20"])
        self.assertEqual((skipped["original_gaps"], skipped["gaps_busy"], skipped["gaps_with_flow"]), (1, 1, 0))
        with self.assertRaisesRegex(ValueError, "occupied slots"):
            verify(lines+["[graph-busy] 13"])
        with self.assertRaisesRegex(ValueError, "occupied frame"):
            verify(lines+["[graph-busy] 13"]*2)
        # A dropped capture requires a fresh seed, even without a MetalFX reset.
        with self.assertRaisesRegex(ValueError, "capture gap"):
            verify([line.replace("[graph-flow] 5 4 3 0", "[graph-flow] 5 0 0 0")
                    for line in lines if not line.startswith("[graph-flow] 4 ")])
        self.assertEqual((proof["all_resets"], proof["all_shared_resets"], proof["all_encoded_pairs"]), (3, 3, 57))
        for old, new in ((lines[0], lines[0].replace("1280x828", "1280x720")),
                         (lines[1], "[graph-reseed] 22"),
                         ("Mac presentation at 21: 21.030 picture=21 previous=0 history=0 spatial=0",
                          "Mac presentation at 21: 0.000 picture=21 previous=0 history=0 spatial=0"),
                         ("[graph-flow] 21 0 0 1", "[graph-flow] 21 20 19 0"),
                         ("[graph-flow] 21 0 0 1", "[graph-flow] 21 0 0 0"),
                         ("[graph-flow] 22 21 21 0", "[graph-flow] 22 21 20 0"),
                         ("[graph-reset] 21 1280 828 1672 1080", "[graph-reset] 21 1280 828 1536 992"),
                         ("[graph-reset] 21 1280 828 1672 1080", ""),
                         ("Metal 4 scene 1280x828 logical 1280x828 migrated=17", ""),
                         ("Play scene-size=540p limit=960x620 dynamic=0", ""),
                         ("Mac presentation at 22: 22.010 picture=22 previous=21 history=21 spatial=0", "")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                bad = lines.copy()
                bad[bad.index(old)] = new
                verify(bad)
        for extra in ("Mac presentation at 65: 4.200 picture=21 previous=20 history=19 spatial=0",
                      "Mac presentation at 65: 0.000 picture=22 previous=21 history=20 spatial=0",
                      "[graph-flow] 21 0 0 1", "[graph-reset] 21 1280 828 1672 1080"):
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                verify(lines + [extra])

    def test_battle_graph_scene_selection(self):
        from mac_battle import battle_graph_environment
        for height in (360, 432, 540, 720, 1080, None):
            h = height or 720
            self.assertEqual(battle_graph_environment(height, False)["G3_SCENE_SIZE"], f"{h*16//9}x{h}")
            self.assertEqual(battle_graph_environment(height, True)["G3_SCENE_SIZE"], f"{h}p")

    def test_mode_and_coverage(self):
        log = ("render-graph mode=2 ops=5 geometry=4 post=1 native_post=0 joined=0 output_pairs=0 exposure_pairs=0 fill_pairs=0 particle_passes=0 particle_depth_passes=0 keep_projection=0 projection_joins=0 direct_z1=0 direct_z2=0 grade_fetch=0 composite_z2=0 reuse_enabled=0 eligible=3 native=3 changes=2 "
               "filter=2 native_filter=1 raw=2 war=2 waw=0 no_blend=3 no_stencil=0 visible=3 indirect=2 feedback=1 "
               "copy=0 ambient=0 volume=0 embedded=0 native_dispatch=0 "
               "snapshot=0 color_resolve=0 resolve_stores=0 resolve_hits=0 shadow_stores=0 shadow_hits=0 depth_resolve=0 scanout=0 scanout_hits=0 migrate=0 temporal_depth=0 temporal_hits=0 native_internal=0 preserved=0 reused=0 clears=0 folded=0 standalone=0 depth_sync=0 native_clear=0 native_sync=0 clear_reuse=0 "
               "queries=0 releases=0 dma=0 native_dma=0 dma_direct=0 dma_fills=0 flushes=0 delivered=0 "
               "draw_packets=5 conditional=3 culled=0 passed=1 disabled=0 gpu_predicated=2 "
               "dispatch_packets=0 empty_dispatch=0 dma_packets=0 empty_dma=0 no_work=0 jobs=1 final=1")
        self.assertEqual(render_graph_receipt([log], "mixed")["native_filter"], 1)
        with self.assertRaises(ValueError):
            render_graph_receipt([log.replace("direct_z2=0", "direct_z2=1")], "mixed")
        for key in ("output_pairs", "exposure_pairs", "fill_pairs", "particle_passes", "particle_depth_passes"):
            with self.assertRaises(ValueError):
                render_graph_receipt([log.replace(f"{key}=0", f"{key}=1")], "mixed")
        for control in ("output", "exposure"):
            key = control + "_pairs"
            pair = (log.replace("ops=5", "ops=6").replace("post=1 ", "post=2 ")
                    .replace("draw_packets=5", "draw_packets=6").replace(f"{key}=0", f"{key}=1"))
            self.assertEqual(render_graph_receipt([pair], "mixed")[key], 1)
            for kwargs in [dict(control=control), dict(readback=True)]:
                with self.assertRaisesRegex(ValueError, "separate encoders"):
                    render_graph_receipt([pair], "mixed", **kwargs)
        fills = (log.replace("ops=5", "ops=6").replace("post=1 ", "post=2 ")
                 .replace("draw_packets=5", "draw_packets=6").replace("fill_pairs=0", "fill_pairs=1"))
        self.assertEqual(render_graph_receipt([fills], "mixed", control="fills")["fill_pairs"], 1)
        particles = fills.replace("particle_passes=0", "particle_passes=1")
        self.assertEqual(render_graph_receipt([particles], "mixed", control="particles")["particle_passes"], 1)
        for kwargs in (dict(readback=True), dict(control="fills")):
            with self.assertRaisesRegex(ValueError, "separate encoders"):
                render_graph_receipt([particles], "mixed", **kwargs)
        # The depth pass can precede two clears even without any indexed particles.
        depth = (fills.replace("ops=6", "ops=7").replace("draw_packets=6", "draw_packets=7").replace("clears=0", "clears=1")
                 .replace("native_clear=0", "native_clear=1").replace("folded=0", "folded=1")
                 .replace("particle_depth_passes=0", "particle_depth_passes=1"))
        self.assertEqual(render_graph_receipt([depth], "mixed", control="particle-depth")["particle_depth_passes"], 1)
        with self.assertRaisesRegex(ValueError, "separate encoders"):
            render_graph_receipt([depth], "mixed", control="particles")
        projection = depth.replace("keep_projection=0 projection_joins=0", "keep_projection=1 projection_joins=1")
        self.assertEqual(render_graph_receipt([projection], "mixed")["projection_joins"], 1)
        for invalid in (projection.replace("keep_projection=1", "keep_projection=0"),
                        projection.replace("projection_joins=1", "projection_joins=2")):
            with self.assertRaises(ValueError):
                render_graph_receipt([invalid], "mixed")
        composite = log.replace("composite_z2=0", "composite_z2=1")
        self.assertEqual(render_graph_receipt([composite], "mixed")["composite_z2"], 1)
        for invalid in (composite.replace("composite_z2=1", "composite_z2=4"),
                        composite.replace("direct_z1=0", "direct_z1=1")):
            with self.assertRaises(ValueError):
                render_graph_receipt([invalid], "mixed")
        scaled = (log.replace("ops=5", "ops=8").replace("migrate=0", "migrate=1")
                  .replace("scanout=0 scanout_hits=0", "scanout=2 scanout_hits=1")
                  .replace("native_internal=0", "native_internal=3"))
        self.assertEqual(render_graph_receipt([scaled], "mixed")["scanout_hits"], 1)
        for invalid in (scaled.replace("scanout_hits=1", "scanout_hits=2"),
                        scaled.replace("migrate=1", "migrate=0"),
                        scaled.replace("native_internal=3", "native_internal=2")):
            with self.assertRaises(ValueError):
                render_graph_receipt([invalid], "mixed")
        temporal = (log.replace("ops=5", "ops=7").replace("temporal_depth=0", "temporal_depth=2")
                    .replace("temporal_hits=0", "temporal_hits=1").replace("native_internal=0", "native_internal=2"))
        self.assertEqual(render_graph_receipt([temporal], "mixed")["temporal_hits"], 1)
        for invalid in (temporal.replace("temporal_hits=1", "temporal_hits=2"),
                        temporal.replace("native_internal=2", "native_internal=1")):
            with self.assertRaises(ValueError):
                render_graph_receipt([invalid], "mixed")
        resolve = (log.replace("ops=5", "ops=6").replace("color_resolve=0", "color_resolve=1")
                   .replace("resolve_stores=0", "resolve_stores=1").replace("resolve_hits=0", "resolve_hits=1")
                   .replace("native_internal=0", "native_internal=1"))
        self.assertEqual(render_graph_receipt([resolve], "mixed")["resolve_hits"], 1)
        for invalid in (resolve.replace("shadow_hits=0", "shadow_hits=1"),
                        resolve.replace("shadow_stores=0", "shadow_stores=1"),
                        resolve.replace("resolve_hits=1", "resolve_hits=2"),
                        resolve.replace("resolve_stores=1", "resolve_stores=2")):
            with self.assertRaises(ValueError):
                render_graph_receipt([invalid], "mixed")
        grade = log.replace("grade_fetch=0", "grade_fetch=1").replace("reuse_enabled=0", "reuse_enabled=1")
        self.assertEqual(render_graph_receipt([grade], "mixed")["grade_fetch"], 1)
        for invalid in (grade.replace("grade_fetch=1", "grade_fetch=5"),
                        grade.replace("reuse_enabled=1", "reuse_enabled=2")):
            with self.assertRaises(ValueError):
                render_graph_receipt([invalid], "mixed")
        strict = log.replace("mode=2", "mode=3")
        with self.assertRaises(ValueError):
            render_graph_receipt([strict], "strict")
        strict = (strict.replace("native=3", "native=5").replace("eligible=3", "eligible=5")
                  .replace("native_post=0", "native_post=1").replace("native_filter=1", "native_filter=2")
                  .replace("feedback=1", "feedback=0"))
        self.assertEqual(render_graph_receipt([strict], "strict")["native"], 5)
        depth = (strict.replace("ops=5", "ops=9").replace("draw_packets=5", "draw_packets=9")
                 .replace("clears=0 folded=0 standalone=0 depth_sync=0 native_clear=0 native_sync=0 clear_reuse=0",
                          "clears=3 folded=1 standalone=2 depth_sync=1 native_clear=3 native_sync=1 clear_reuse=1"))
        self.assertEqual(render_graph_receipt([depth], "strict")["clear_reuse"], 1)
        for key in ("native_clear=3", "native_sync=1", "clear_reuse=1"):
            with self.assertRaises(ValueError):
                render_graph_receipt([depth.replace(key, key[:-1]+"0")], "strict")
        skipped = (strict.replace("ops=5", "ops=8").replace("draw_packets=5", "draw_packets=6")
                   .replace("conditional=3", "conditional=4").replace("culled=0", "culled=1")
                   .replace("dispatch_packets=0", "dispatch_packets=1").replace("empty_dispatch=0", "empty_dispatch=1")
                   .replace("dma_packets=0", "dma_packets=1").replace("empty_dma=0", "empty_dma=1")
                   .replace("no_work=0", "no_work=3"))
        periodic = strict.replace("jobs=1 final=1", "jobs=60 final=0")
        terminal = skipped.replace("jobs=1", "jobs=61")
        self.assertEqual(render_graph_receipt([periodic, terminal], "strict")["no_work"], 3)
        for rows in ([periodic], [periodic, periodic, terminal], [terminal], [strict, strict],
                     [periodic, terminal.replace("jobs=61", "jobs=120")], [strict.replace("final=1", "final=2")]):
            with self.assertRaises(ValueError):
                render_graph_receipt(rows, "strict")
        for field in ("conditional", "culled", "passed", "gpu_predicated", "draw_packets", "dispatch_packets",
                      "dma_packets", "empty_dispatch", "empty_dma", "no_work"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                render_graph_receipt([skipped.replace(field+"=", field+"=9")], "strict")
        dma = (log.replace("ops=5", "ops=11").replace("dma_packets=0", "dma_packets=3")
               .replace(" dma=0 native_dma=0 dma_direct=0 dma_fills=0 flushes=0",
                        " dma=3 native_dma=3 dma_direct=1 dma_fills=1 flushes=3"))
        self.assertEqual(render_graph_receipt([dma], "mixed")["dma_direct"], 1)
        for broken in (dma.replace("native_dma=3", "native_dma=2"),
                       dma.replace("dma_fills=1", "dma_fills=3"),
                       dma.replace("dma_direct=1", "dma_direct=3"),
                       dma.replace("dma_packets=3", "dma_packets=4"),
                       dma.replace("flushes=3", "flushes=2").replace("ops=11", "ops=10"),
                       dma.replace(" dma_direct=1", "")):
            with self.assertRaises(ValueError):
                render_graph_receipt([broken], "mixed")
        compute = (log.replace("ops=5", "ops=6").replace("embedded=0", "embedded=1")
                   .replace("dispatch_packets=0", "dispatch_packets=1"))
        complete = compute.replace("native_dispatch=0", "native_dispatch=1")
        self.assertEqual(render_graph_receipt([complete], "mixed")["embedded"], 1)
        aux = log.replace("ops=5", "ops=6").replace("snapshot=0", "snapshot=1")
        ready = aux.replace("native_internal=0", "native_internal=1").replace("preserved=0", "preserved=1")
        self.assertEqual(render_graph_receipt([ready], "mixed")["preserved"], 1)
        release = log.replace("ops=5", "ops=6").replace("releases=0", "releases=1")
        pending = release.replace("jobs=1 final=1", "jobs=60 final=0")
        done = pending.replace("delivered=0", "delivered=1").replace("final=0", "final=1")
        self.assertEqual(render_graph_receipt([pending, done], "mixed")["delivered"], 1)
        with self.assertRaises(ValueError):
            render_graph_receipt([release], "mixed")
        for sample in ([], [release.replace("delivered=0", "delivered=2")], [log.replace("ops=5", "ops=6")],
                       [compute], [aux], [log.replace("folded=0", "folded=1")], [ready.replace("reused=0", "reused=2")], [ready.replace("preserved=1", "preserved=2")], [complete.replace("ops=6", "ops=5")], [log.replace("mode=2", "mode=1")], [log.replace("native=3", "native=2")],
                       [log.replace("visible=3", "visible=5")], [log + " raw=0"], [log.replace(" raw=2", "")], [log.replace("raw=2", "raw=-1")],
                       [log.replace("post=1", "post=2")], [log.replace("filter=2", "filter=6")],
                       [log, log.replace("changes=2", "changes=1")],
                       [log.replace("native_filter=1", "native_filter=3")]):
            with self.assertRaises(ValueError):
                render_graph_receipt(sample, "mixed")
        control = log.replace("mode=2", "mode=1").replace("native=3", "native=0")
        control = control.replace("native_filter=1", "native_filter=0").replace("no_blend=3", "no_blend=0")
        self.assertEqual(render_graph_receipt([control], "observe")["native"], 0)

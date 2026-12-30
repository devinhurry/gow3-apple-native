# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import metal_frame_graph as graph

TRACE = """job 50
begin 0 R 0
image color 0 a a 0 0 8 4 1 1 80 1
actions 0 0 2 1
end 0 0
image ps 0 a b 0 0 8 4 1 1 81 1
begin 1 R 1
image color 0 c c 0 0 8 4 1 1 80 1
actions 0 0 1 1
draw 0000000000000001 0000000000000002 3 1 0 0
break 7 0
end 1 1
eop 58 2 31
image output 2 c c 0 0 8 4 1 1 80 1
seal 58"""
LOG = """VideoOut guest-eop job=58 accepted=58 slot=2 writerSlot=2 storage=1 write=31 directMatch=1 retired=58 open=0
[graph-flip] 43 58 2 31
[gnm-program] F50 1 first-ps 0000000000000002 8 4 1
[gpuprof] F50 0 1.0 us render pass 80 8x4 colors 1 depth 0 loads 0 draws 0 start +0.0 seg 0 load 0 KB store 0 KB fmt 80/0
[gpuprof] F50 1 3.0 us render pass 81 8x4 colors 1 depth 0 loads 1 draws 1 start +2.0 seg 1 load 0 KB store 0 KB fmt 80/0
[gpuprof] frame 50: render 0.00 ms, compute / copy 0.00 ms over 2 encoders (2 render passes, attachments load 0.0 MB store 0.0 MB), first start to last end 0.01 ms"""


def fixture(trace=TRACE, log=LOG):
    job = graph.read_trace(trace.splitlines())[50]
    graph.join_job(job, graph.read_log(log.splitlines()))
    graph.dependencies(job)
    return job


class FrameGraph(unittest.TestCase):
    def test_resolve_store_produces_a_distinct_single_sample_image(self):
        trace = TRACE.replace("8 4 1 1 80 1\nactions 0 0 2 1", "8 4 1 2 81 1\nactions 0 0 2 3\n"
                              "image resolve 0 r r 0 0 8 4 1 1 81 1").replace("ps 0 a b", "ps 0 r b")
        job = fixture(trace)
        target = job["nodes"][0]["images"][1]
        self.assertIn((0, 1, target["resource"], "color", "ps"), job["edges"])
        self.assertEqual(graph.color_resolves(job), [
            dict(writer=0, path="standalone", format=81, slot=0, end=None, readers=[1], across_segments=[1])])
        # The same resource at a different writer is not a consumer of this version.
        job["nodes"][0].update(count=3)
        job["nodes"][0]["break"] = "longpass"
        job["edges"] = [(1, 2, target["resource"], "color", "output")]
        self.assertEqual(graph.color_resolves(job), [
            dict(writer=0, path="store", format=81, slot=0, end="longpass", readers=[], across_segments=[])])
        for bad in (trace.replace("actions 0 0 2 3", "actions 0 0 2 1"),
                    trace.replace("resolve 0 r r", "resolve 0 a r"),
                    trace.replace("resolve 0 r r", "resolve 1 r r"),
                    trace.replace("1 1 81 1", "1 1 80 1", 1),
                    trace.replace("image resolve 0 r r 0 0 8 4 1 1 81 1\n", "")):
            with self.assertRaises(ValueError):
                fixture(bad)

    def test_tile_output_has_distinct_storage_and_encoded_channels(self):
        trace = TRACE.replace("8 4 1 1 80 1\nactions 0 0 2 1", "8 4 1 2 81 1\nactions 0 0 2 1\n"
                              "image tile 0 r r 0 0 8 4 1 1 80 1").replace("ps 0 a b", "ps 0 r b")
        trace = trace.replace("end 0 0", "draw 0000000000000001 0000000000000002 3 1 0 0\nend 0 1")
        log = LOG.replace("draws 0", "draws 1").replace("[gnm-program] F50 1",
            "[gnm-program] F50 0 first-ps 0000000000000002 8 4 1\n[gnm-program] F50 1")
        job = fixture(trace, log)
        target = job["nodes"][0]["images"][1]
        self.assertIn((0, 1, target["resource"], "color", "ps"), job["edges"])
        self.assertEqual(graph.color_resolves(job), [
            dict(writer=0, path="tile", format=80, slot=0, end=None, readers=[1], across_segments=[1])])
        for bad in (trace.replace("tile 0 r r", "tile 0 a r"), trace.replace("tile 0 r r", "tile 1 r r"),
                    trace.replace("1 2 81 1", "1 2 80 1"), trace.replace("1 1 80 1", "1 1 81 1", 1)):
            with self.assertRaises(ValueError):
                fixture(bad, log)

    def test_composite_requires_msaa_depth_in_slot_zero(self):
        z = dict(role="ps", slot=0, format=260, samples=2)
        node = dict(kind="R", count=1, programs=[dict(shader="475a4146e3a74097")],
                    images=[dict(role="color", format=81)] * 2,
                    draws=[dict(bindings=[z, dict(role="ps", slot=1), dict(role="ps", slot=2)])])
        self.assertEqual(graph.stage(node, set()), "双目标合成（双采样第 0 个样本，直读深度）")
        z.update(format=55, samples=1)
        self.assertEqual(graph.stage(node, set()), "双目标合成")

    def test_particle_depth_requires_distinct_input_and_stencil_clear(self):
        source = dict(role="ps", format=260, root=4)
        node = dict(kind="R", count=3, programs=[dict(op="first-ps", shader="cf6a05f19eaf8a09")],
                    images=[dict(role="color", format=80, load=0, root=i) for i in (1, 2)] +
                           [dict(role=r, load=2, root=3) for r in ("depth", "stencil")],
                    draws=[dict(ps="cf6a05f19eaf8a09", indices=3, bindings=[source])] +
                          [dict(ps="2bde139bde4ef56e", indices=4, bindings=[]) for _ in range(2)])
        self.assertEqual(graph.stage(node, set()), "深度生成与双目标填充")
        node["count"] += 1
        node["draws"].append(dict(ps="30e354c9fa8dbe71"))
        self.assertEqual(graph.stage(node, set()), "深度生成、双目标填充与粒子绘制")
        source["root"] = 1
        with self.assertRaises(ValueError):
            graph.stage(node, set())
        source["root"] = 4
        node["images"][-1]["load"] = 1
        with self.assertRaises(ValueError):
            graph.stage(node, set())

    def test_particle_prefix_requires_two_full_strips_and_depth(self):
        node = dict(kind="R", count=3, programs=[dict(op="first-ps", shader="2bde139bde4ef56e")],
                    images=[dict(role="color", format=80, load=0, root=i) for i in (1, 2)] +
                           [dict(role="depth", load=1, root=3)],
                    draws=[dict(ps="2bde139bde4ef56e", indices=4, bindings=[]) for _ in range(2)] +
                          [dict(ps="30e354c9fa8dbe71")])
        self.assertEqual(graph.stage(node, set()), "双目标填充与粒子绘制")
        node["draws"].pop()
        node["count"] = 2
        self.assertEqual(graph.stage(node, set()), "双目标填充（未接入粒子）")
        node["images"][1]["root"] = 3
        with self.assertRaises(ValueError):
            graph.stage(node, set())

    def test_mapped_fills_keep_two_writers(self):
        trace = TRACE.replace("actions 0 0 2 1\nend 0 0",
                              "actions 0 0 0 1\nimage color 1 d d 0 0 8 4 1 1 81 1\nactions 0 0 0 1\nend 0 2")
        trace = trace.replace("begin 1 R", "image ps 1 d d 0 0 8 4 1 1 80 1\nbegin 1 R")
        label = "[gnm-program] F50 0 fullscreen 2bde139bde4ef56e 8 4 1\n"
        log = label*2 + LOG.replace("colors 1 depth 0 loads 0 draws 0", "colors 2 depth 0 loads 0 draws 2")
        job = fixture(trace, log)
        self.assertEqual(graph.stage(job["nodes"][0], set()), "双目标填充")
        self.assertEqual(len({edge[2] for edge in job["edges"] if edge[:2] == (0, 1)}), 2)
        for bad in (trace.replace("color 1 d d", "color 1 a a"),
                    trace.replace("actions 0 0 0 1", "actions 0 0 1 1"),
                    trace.replace("1 1 81 1", "1 1 80 1")):
            with self.assertRaises(ValueError):
                fixture(bad, log)
        with self.assertRaises(ValueError):
            fixture(trace, log[len(label):])

    def test_grade_attachment_load_and_lut(self):
        lut = dict(role="ps", slot=1, depth=32)
        node = dict(kind="R", count=1, programs=[dict(shader="a8c2265fd27a6203")],
                    images=[dict(role="color", format=80, load=1)], draws=[dict(bindings=[lut])])
        self.assertEqual(graph.stage(node, set()), "颜色分级（片上读取）")
        node["draws"][0]["bindings"].insert(0, dict(role="ps", slot=0, depth=1))
        self.assertEqual(graph.stage(node, set()), "颜色分级（快照采样）")

    def test_joined_output_requires_ordered_programs_and_distinct_input(self):
        trace = TRACE.replace("image ps 0 a b 0 0 8 4 1 1 81 1\n", "")
        trace = trace.replace("draw 0000000000000001 0000000000000002 3 1 0 0\nbreak 7 0\nend 1 1",
                              "image sample 0 a b 0 0 8 4 1 1 80 1\nend 1 2")
        log = LOG.replace("draws 1", "draws 2").replace(
            "first-ps 0000000000000002 8 4 1",
            "fullscreen 2bde139bde4ef56e 8 4 1\n[gnm-program] F50 1 fullscreen 6d2dc8a47f6d9c23 8 4 1")
        job = fixture(trace, log)
        self.assertEqual(job["draws"], 2)
        self.assertEqual(graph.stage(job["nodes"][1], set()), "全屏填充与输出转换")
        with self.assertRaises(ValueError):
            fixture(trace.replace("sample 0 a", "sample 0 c"), log)
        with self.assertRaises(ValueError):
            fixture(trace, log.replace("2bde139bde4ef56e", "6d2dc8a47f6d9c23"))

    def test_temporal_depth_checks_the_actual_sampled_image_and_output(self):
        source = dict(role="sample", slot=0, format=260, width=8, height=4, samples=2, root="z")
        target = dict(role="write", slot=1, format=55, width=8, height=4, samples=1, root="r")
        node = dict(kind="C", count=0, images=[source, target],
                    programs=[dict(op="temporal-depth", size=[8, 4, 2])])
        self.assertEqual(graph.stage(node, set()), "时域深度提取")
        for change in (dict(root="z"), dict(slot=0), dict(format=260), dict(samples=2), dict(width=4)):
            with self.assertRaises(ValueError):
                graph.stage(dict(node, images=[source, dict(target, **change)]), set())
        source.update(samples=1)
        with self.assertRaises(ValueError):
            graph.stage(node, set())
        node["programs"][0]["size"][2] = 1
        self.assertEqual(graph.stage(node, set()), "时域深度提取")

    def test_scene_color_follows_only_the_resolved_slot_and_loaded_versions(self):
        def color(name, slot=0, samples=2, store=1):
            return dict(resource=name, role="color", slot=slot, samples=samples, store=store)

        def render(*images):
            return dict(kind="R", programs=[], images=list(images))

        nodes = [render(color("scene")), render(color("scene")), render(color("scene")),
                 render(color("scene", store=3), color("other", 1, store=3),
                        dict(resource="flat", role="resolve", slot=0),
                        dict(resource="unused", role="resolve", slot=1)),
                 dict(kind="R", id=4, programs=[dict(shader="475a4146e3a74097")])]
        # Reusing the same storage after a clear must not classify the old pass.
        edges = [(1, 2, "scene", "color", "load"), (2, 3, "scene", "color", "load"),
                 (3, 4, "flat", "color", "ps")]
        job = dict(nodes=nodes, edges=edges)
        self.assertEqual(graph.scene_color_writers(job), {1: {"scene"}, 2: {"scene"}, 3: {"scene"}})
        nodes[3]["images"][0]["store"] = 1
        self.assertEqual(graph.scene_color_writers(job), {})
        nodes[3]["images"][2]["role"] = "tile"
        self.assertEqual(graph.scene_color_writers(job), {1: {"scene"}, 2: {"scene"}, 3: {"scene"}})
        nodes[3]["images"][0]["store"] = 3
        self.assertEqual(graph.scene_color_writers(job), {})
        # A direct single-sample writer needs no resolve.
        nodes[3] = render(color("flat", samples=1))
        self.assertEqual(graph.scene_color_writers(job), {3: {"flat"}})

    def test_exposure_tail_tracks_both_outputs(self):
        images = [dict(role=role, slot=i, width=w, height=h, samples=1, root=str(i), format=65)
                  for i, (role, w, h) in enumerate([("sample", 40, 45), ("write", 8, 9), ("write", 1, 1)])]
        node = dict(kind="C", count=0, images=images, programs=[dict(op="exposure-tail", shader="7c0bee17cbe29a81")])
        self.assertEqual(graph.stage(node, set()), "曝光缩减（线程组）")
        images[-1]["root"] = images[0]["root"]
        with self.assertRaises(ValueError):
            graph.stage(node, set())

    def test_final_resize_follows_the_sampled_color_version(self):
        trace = TRACE.replace("image ps 0 a b 0 0 8 4 1 1 81 1\n", "").replace(
            "actions 0 0 1 1\ndraw 0000000000000001 0000000000000002 3 1 0 0",
            "actions 0 0 0 1\nimage sample 0 a a 0 0 4 2 1 1 80 1").replace("break 7 0\n", "").replace("8 4", "4 2", 1)
        log = LOG.replace("first-ps 0000000000000002 8 4", "resize 0000000000000000 4 2")
        self.assertEqual(fixture(trace, log)["scaled_output"],
                         dict(encoder=1, writer=0, source=[4, 2], output=[8, 4]))
        for bad in (trace.replace("sample 0 a a", "sample 0 c c"),
                    trace.replace("0 0 2 1", "0 0 2 0"),
                    trace.replace("output 2 c c 0 0 8", "output 2 c c 0 0 9"),
                    trace.replace("4 2 1 1 80", "4 2 1 2 80"),
                    trace.replace("sample 0 a a 0 0 4", "sample 0 a a 0 0 5")):
            with self.assertRaises(ValueError):
                fixture(bad, log)

    def test_resize_labels_follow_attachment(self):
        for role, label in (("color", "颜色缩放"), ("depth", "深度缩放")):
            node = dict(kind="R", count=1, images=[dict(role=role)], programs=[dict(op="resize")])
            self.assertEqual(graph.stage(node, set()), label)

    def test_flip_and_views(self):
        job = fixture()
        self.assertEqual((job["flip"], job["draws"], job["encoder_us"]), (43, 1, 4.0))
        self.assertEqual(job["edges"], [(0, 1, "T001", "color", "ps"), (1, 2, "T002", "color", "output")])
        self.assertEqual(job["inputs"], [(1, "T002", "color", "load", "external")])

    def test_joined_motion_prefix_preserves_draw_order(self):
        prefix = "29966d1be34790b4"
        trace = TRACE.replace("0000000000000002", prefix)
        log = LOG.replace("0000000000000002", prefix)
        self.assertEqual(graph.stage(fixture(trace, log)["nodes"][1], set()), "运动矢量准备")
        trace = trace.replace("break 7", "draw d0b03eeba10c6e6b d0b03eebc03ffde3 120 1 0 0\nbreak 7")
        combined = fixture(trace.replace("end 1 1", "end 1 2"), log.replace("draws 1", "draws 2"))
        node = combined["nodes"][1]
        self.assertEqual(graph.stage(node, set()), "运动矢量准备与绘制")
        self.assertEqual([d["indices"] for d in node["draws"]], [3, 120])
        self.assertEqual(combined["draws"], 2)

    def test_depth_and_stencil_views_remain_separate_dependencies(self):
        trace = TRACE.replace("image color 0 a a 0 0 8 4 1 1 80 1",
                              "image depth 0 a a 0 0 8 4 1 1 260 1\nactions 0 0 2 1\n"
                              "image stencil 0 a a 0 0 8 4 1 1 260 1")
        trace = trace.replace("image ps 0 a b 0 0 8 4 1 1 81 1\nbegin 1 R 1",
                              "begin 1 R 1\nimage sample 0 a a 0 0 8 4 1 1 260 1\n"
                              "image sample 1 a b 0 0 8 4 1 1 261 1")
        shader = "29966d1be34790b4"
        job = fixture(trace.replace("0000000000000002", shader), LOG.replace("0000000000000002", shader))
        node = job["nodes"][1]
        for plane in ("depth", "stencil"):
            self.assertIn((0, 1, "T001", plane, "sample"), job["edges"])
        self.assertEqual(graph.stage(node, set()), "运动矢量准备（直读深度和模板）")
        node["images"][0]["samples"] = 2
        self.assertEqual(graph.stage(node, set()), "运动矢量准备")
        node["images"][1]["samples"] = 2
        self.assertEqual(graph.stage(node, set()), "运动矢量准备（双采样第 0 个样本，直读深度和模板）")
        node["images"][1]["root"] = "another"
        self.assertEqual(graph.stage(node, set()), "运动矢量准备")
        node["images"].pop(1)
        node["programs"][0]["shader"] = "782d705bc1c01219"
        self.assertEqual(graph.stage(node, set()), "全分辨率深度转换（双采样第 0 个样本，直读深度）")
        node["images"][0]["samples"] = 1
        self.assertEqual(graph.stage(node, set()), "全分辨率深度转换（直读深度）")

    def test_discard_breaks_version(self):
        job = fixture(TRACE.replace("2 1\nend 0", "2 0\nend 0"))
        self.assertEqual(len(job["edges"]), 1)
        self.assertIn((1, "T001", "color", "ps", "discarded"), job["inputs"])

    def test_clear_without_timestamp_keeps_ordinal(self):
        log = "\n".join(line for line in LOG.splitlines() if "F50 0 " not in line)
        job = fixture(log=log)
        self.assertIsNone(job["nodes"][0]["us"])
        self.assertEqual(job["nodes"][1]["us"], 3.0)

    def test_query_counter_and_dispatch(self):
        job = fixture()
        producer, draw = job["nodes"]
        producer["visibility"] = [7, 13, 5]
        draw["id"] = 2
        draw["draws"][0].update(predicate=1, counter=[7, 16])
        job["nodes"].insert(1, dict(id=1, kind="C", programs=[dict(op="predicate")],
                                    count=0, images=[], draws=[], us=1.1))
        job["outputs"][0]["after"] = 3
        graph.dependencies(job)
        self.assertIn((0, 1, "Q7", "buffer", "visibility"), job["edges"])
        self.assertIn((1, 2, "indirect", "buffer", "predicate"), job["edges"])

    def test_six_separate_jobs_and_previous_flip(self):
        jobs, logs = {}, ["[graph-flip] 42 57 1 19"]
        for offset in range(6):
            text = TRACE.replace("job 50", f"job {50+offset}").replace("58", str(58+offset))
            text = text.replace("eop ", "commit 0 query\ncommit 1 present\neop ")
            jobs.update(graph.read_trace(text.splitlines()))
            line = LOG.replace("F50", f"F{50+offset}").replace("frame 50:", f"frame {50+offset}:")
            logs.extend(line.replace("58", str(58+offset)).replace("] 43 ", f"] {43+offset} ").splitlines())
        summary = dict(run_ok=True, anchor=40, pass_split_policy=dict(device="test"),
                       reference_inputs_within_tolerance=True)
        capture = jobs, graph.read_log(logs), summary
        comparison = graph.compare(capture)
        self.assertEqual(comparison["median_us"]["颜色绘制"], 3.0)
        self.assertEqual([r["flip"] for r in comparison["frames"]], list(range(43, 49)))
        with self.assertRaisesRegex(ValueError, "Previous flip"):
            graph.frame((jobs, graph.read_log(logs[1:]), summary), 50)

    def test_display_includes_delayed_interpolation_reads(self):
        log = LOG + """
[graph-source] 43 31 2 140 1 0 1 2
Mac presentation at 44: 1.050 picture=31 previous=30 history=29 spatial=1
Mac presentation at 45: 0.000 picture=31 previous=0 history=0 spatial=1
Mac presentation at 45: 1.100 picture=32 previous=31 history=30 spatial=1
Mac presentation at 46: 1.150 picture=33 previous=32 history=31 spatial=1"""
        self.assertEqual(fixture(log=log)["display"]["confirmed"],
                         dict(original=0, endpoint=1, previous=1, history=1, spatial=1))
        for bad in (log.replace("43 31 2", "43 31 1"), log.replace("history=31", "history=30"),
                    log.replace("history=29 spatial=1", "history=29 spatial=0")):
            with self.assertRaises(ValueError):
                fixture(log=bad)

    def test_ping_pong_requires_binding_not_just_load(self):
        nodes = [dict(id=i, images=[dict(role="color", resource=r, width=8, height=4,
                                        samples=1, format=80)]) for i, r in enumerate("abab")]
        edges = [(0, 1, "a", "color", "ps"), (1, 2, "b", "color", "ps"), (2, 3, "a", "color", "load")]
        self.assertEqual(graph.ping_pong(dict(nodes=nodes, edges=edges)), {0, 1, 2})

    def test_stale_or_partial(self):
        for trace, log in [(TRACE[:-8], LOG), (TRACE, LOG.replace("directMatch=1", "directMatch=0")),
                           (TRACE.replace("a b 0 0", "a b 1 0"), LOG), (TRACE, LOG.replace("2 31", "2 30")),
                           (TRACE, LOG.replace("F50 0", "F50 1")), (TRACE, LOG.replace("F50 1 3.0", "bad")),
                           (TRACE.replace("end 1 1", "end 1 2"), LOG),
                           (TRACE.replace("output 2 c", "output 2 x"), LOG)]:
            with self.subTest(trace=trace, log=log), self.assertRaises(ValueError):
                fixture(trace, log)

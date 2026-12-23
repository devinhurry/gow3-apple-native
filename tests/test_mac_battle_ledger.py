#!/usr/bin/env python3
"""Offline tests using only synthetic battle summaries."""

import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "tools/mac_battle_ledger.py"
spec = importlib.util.spec_from_file_location("mac_battle_ledger", SCRIPT)
ledger = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ledger)


def summary(**changes):
    data = {
        "rom_bytes": 4096, "credits_movie": False,
        "anchor": 2000, "window": {"first_output": 2660, "last_output": 3380},
        "measurement_complete": True, "run_ok": True, "diagnostic": False,
        "window_requested": True, "single_sample": False, "capture_missing": False,
        "gpu_encoder_sample_period": 0, "cut_busy": None, "pass_split": None,
        "capture_end_requested": True, "trace_enabled": True,
        "frame_tolerance": 0,
        "reference_inputs_exact": True, "inputs_skipped": [],
        "binary_sha256": "a" * 64, "expected_profile_windows": 12,
        "process_exit_code": 0, "failures_entire_log": [], "controller_failure": None,
        "rates": {"host_rendered_slot_flag_fps": 30.25},
        "pixel_check": {"paths": ["shared buffer"], "different_outputs_per_second": 29.75, "different_outputs": 719,
                        "outputs_compared": 720, "readback_and_compare_ms_per_output": 1.1},
        "display": {"presented_per_second": 28.0, "confirmed": 720, "unconfirmed": 0},
        "replay": {"gpu_feedback_ms_per_output": 20.0, "worker_wait_ms_per_output": 4.0,
                   "missing_gpu_feedback_samples": 0},
        "gnm_cpu_ms_per_job": 10.0,
        "result_waits": {"complete": True, "reasons": {"predicate": {"ms_per_output": 3.0}}},
    }
    data.update(changes)
    return data


def write_summary(root, name, data):
    directory = root / name
    directory.mkdir()
    (directory / "summary.json").write_text(json.dumps(data), encoding="utf-8")


class LedgerTests(unittest.TestCase):
    def test_natural_order_missing_and_failures_are_not_zero(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            write_summary(root, "battle10", summary())
            write_summary(root, "battle2b", {"run_ok": False, "controller_failure": "bad | input\nstop"})
            write_summary(root, "battle2", summary(diagnostic=True, single_sample=True))
            (root / "battle3").mkdir()
            (root / "battle3/summary.json").write_text("{invalid", encoding="utf-8")
            (root / "battle4").mkdir()  # No summary, so this is not a recorded run.
            records = ledger.scan(root)
            self.assertEqual([r[0] for r in records], ["battle2", "battle2b", "battle3", "battle10"])
            text = ledger.render(root, records)
            lines = [line for line in text.splitlines() if line.startswith("| battle")]
            self.assertIn("数据完整<br>诊断是<br>运行通过", lines[0])
            self.assertIn("单采样 开", lines[0])
            self.assertIn("绘制标记 30.250", lines[0])
            self.assertIn("像素变化 29.750（719/720）", lines[0])
            self.assertIn("确认显示 28.000（确认 720；未确认 0）", lines[0])
            self.assertIn("aaaaaaaaaaaa", lines[0])
            self.assertIn("数据未记录<br>诊断未记录<br>运行未通过", lines[1])
            self.assertIn("失败记录 未记录", lines[1])
            self.assertIn("停止原因 bad \\| input stop", lines[1])
            self.assertIn("摘要无法读取：JSONDecodeError", lines[2])
            self.assertIn("首条摘要", lines[3])  # Do not compare across an unreadable record.
            self.assertNotIn("| battle4 |", text)

    def test_refresh_separates_images_and_escapes_notes(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            output = root / "mac-battle-ledger.md"
            ledger.refresh(root)
            self.assertFalse(output.exists())
            output.write_text(ledger.MARKER + "\n", encoding="utf-8")
            for i in (1, 2):
                path = root / f"battle{i}"
                path.mkdir()
                data = summary(rom_bytes=i * 4096, run_note="foo | <bar>")
                (path / "summary.json").write_text(json.dumps(data), encoding="utf-8")
            ledger.refresh(root)
            text = output.read_text(encoding="utf-8")
            self.assertIn("镜像字节数 4096→8192", text)
            self.assertIn(r"foo \| &lt;bar&gt;", text)

    def test_explicit_unknowns_and_no_fabricated_comparability(self):
        previous = summary()
        same = summary(binary_sha256="b" * 64)
        self.assertIn("程序 SHA 变化", ledger.changes(previous, same))
        self.assertIn("仅供观察", ledger.changes(previous, same))
        no_inputs = summary(reference_inputs_exact=False, inputs_skipped=[{"phase": "prelude"}])
        self.assertIn("输入未精确匹配，不宜直接比较", ledger.changes(previous, no_inputs))
        different = summary(single_sample=True, diagnostic=True)
        self.assertIn("单采样 关→开", ledger.changes(previous, different))
        self.assertIn("条件有差异，不宜直接比较", ledger.changes(previous, different))
        fewer = summary(expected_profile_windows=11)
        self.assertIn("完整区间数变化", ledger.changes(previous, fewer))
        partial = summary(measurement_complete=False)
        self.assertIn("存在不完整或未通过", ledger.changes(previous, partial))
        missing = summary()
        del missing["pass_split"]
        self.assertIn("pass-split 未记录", ledger.conditions(missing))
        self.assertIn("pass-split 未指定", ledger.conditions(previous))
        self.assertIn("条件未全记录，不宜直接比较", ledger.changes(previous, missing))
        unknown = summary(window_requested=None)
        self.assertIn("条件未全记录，不宜直接比较", ledger.changes(unknown, unknown))
        no_skip_record = summary()
        del no_skip_record["inputs_skipped"]
        self.assertIn("跳过输入未确认，不宜直接比较", ledger.changes(previous, no_skip_record))

    def test_historical_notes_and_gpu_missing_are_explicit(self):
        rows = [("battle18d", summary(), None),
                ("battle19", summary(measurement_complete=False, run_ok=False,
                                     replay={"missing_gpu_feedback_samples": 1}), None),
                ("battle48", summary(), None)]
        text = ledger.render(Path("/tmp/example"), rows)
        self.assertIn("关闭前奏输入的临时脚本", text)
        self.assertIn("GPU 样本缺失 1", text)
        self.assertIn("旧版统计有 GPU 样本和像素窗口缺失", text)
        self.assertIn("与 47 同程序，分段门槛 128", text)

    def test_cli_creates_refreshes_and_preserves_unrelated_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            write_summary(root, "battle2", summary())
            command = [sys.executable, "-B", SCRIPT, "--root", root]
            first = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(first.returncode, 0, first.stderr)
            target = root / "mac-battle-ledger.md"
            self.assertTrue(target.read_text().startswith(ledger.MARKER))
            write_summary(root, "battle10", summary())
            second = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(second.returncode, 0, second.stderr)
            text = target.read_text()
            self.assertLess(text.index("| battle2 |"), text.index("| battle10 |"))
            other = root / "personal.md"
            other.write_text("keep my notes", encoding="utf-8")
            denied = subprocess.run([*command, "--output", other], capture_output=True, text=True)
            self.assertNotEqual(denied.returncode, 0)
            self.assertEqual(other.read_text(), "keep my notes")
            link = root / "link.md"
            link.symlink_to(target)
            denied = subprocess.run([*command, "--output", link], capture_output=True, text=True)
            self.assertNotEqual(denied.returncode, 0)
            self.assertEqual(target.read_text(), text)
            self.assertEqual(list(root.glob(".mac-battle-ledger-*")), [])


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Summarize local Mac battle*/summary.json files as a private Markdown ledger."""

import argparse
import html
import json
import math
import os
from pathlib import Path
import re
import tempfile


DEFAULT_ROOT = Path("/Volumes/Example/Builds/GOW3-CUSA01740")
MARKER = "<!-- GOW3_MAC_BATTLE_LEDGER_V1 -->"
DOC = Path(__file__).resolve().parents[1] / "docs/ios-metal4-migration.md"

# These historical conditions were documented outside the older summary
# schema. They describe those named runs only, not causes of their results.
HISTORY = {
    "battle18d": "迁移台账：关闭前奏输入的临时脚本；旧版通过标记不等同现行完整性检查。",
    "battle19": "迁移台账：旧版统计有 GPU 样本和像素窗口缺失，仅供排障。",
    "battle45": "迁移台账：查询池实验，分段门槛 256。",
    "battle46": "迁移台账：编码器屏障实验，分段门槛 256。",
    "battle47": "迁移台账：PM4 前瞻实验，分段门槛 256。",
    "battle48": "迁移台账：与 47 同程序，分段门槛 128。",
    "battle54": "测试包，另开 CPU 采样并同时从 NAS 复制本体，受额外负载影响。仅用于定位热点。",
    "battle55": "首次用完整本体测试，旧脚本停在主菜单。手动抓图定位，未进入首战。",
    "battle49": "迁移台账：与 47 同程序，分段门槛 64。",
}

CONDITIONS = (
    ("rom_bytes", "镜像字节数", "number"),
    ("credits_movie", "片头影片", "flag"),
    ("window_requested", "窗口", "flag"),
    ("single_sample", "单采样", "flag"),
    ("capture_missing", "缺失记录采集", "flag"),
    ("gpu_encoder_sample_period", "GPU 采样间隔", "number"),
    ("cut_busy", "cut-busy", "optional"),
    ("pass_split", "pass-split", "optional"),
    ("capture_end_requested", "末尾截图", "flag"),
    ("trace_enabled", "跟踪", "flag"),
    ("frame_tolerance", "输入容差帧", "number"),
)


def natural_key(name):
    return tuple((1, int(part)) if part.isdigit() else (0, part.casefold())
                 for part in re.split(r"(\d+)", name)) + ((0, name),)


def escape(value):
    return html.escape(str(value), quote=False).replace("|", "\\|").replace("\r", " ").replace("\n", " ")


def get(data, *keys):
    for key in keys:
        if not isinstance(data, dict) or key not in data:
            return None
        data = data[key]
    return data


def number(value, digits=3):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        return "未记录"
    return f"{value:.{digits}f}"


def count(value):
    return str(value) if type(value) is int and value >= 0 else "未记录"


def state(value, true, false):
    return true if value is True else false if value is False else "未记录"


def condition(data, key, kind):
    if key not in data:
        return "未记录"
    value = data[key]
    if kind == "flag":
        return state(value, "开", "关")
    if value is None and kind == "optional":
        return "未指定"
    return count(value)


def condition_known(data, key, kind):
    if key not in data:
        return False
    value = data[key]
    if kind == "flag":
        return value is True or value is False
    if kind == "optional" and value is None:
        return True
    return type(value) is int and value >= 0


def sha(data):
    value = data.get("binary_sha256")
    return value.lower() if isinstance(value, str) and re.fullmatch(r"[0-9a-fA-F]{64}", value) else None


def relative_window(data):
    anchor = data.get("anchor")
    window = data.get("window")
    if type(anchor) is not int or not isinstance(window, dict):
        return None
    first, last = window.get("first_output"), window.get("last_output")
    if type(first) is not int or type(last) is not int or first > last:
        return None
    return (first - anchor, last - anchor)


def conditions(data):
    lines = [f"{label} {condition(data, key, kind)}" for key, label, kind in CONDITIONS]
    paths = get(data, "pixel_check", "paths")
    lines.append("像素校验 " + (escape("、".join(paths)) if isinstance(paths, list) and paths and
                             all(isinstance(path, str) for path in paths) else "未记录"))
    window = relative_window(data)
    lines.append("锚点后窗口 " + (f"{window[0]:+d} 至 {window[1]:+d}" if window else "未记录"))
    exact = state(data.get("reference_inputs_exact"), "精确", "非精确")
    skipped = data.get("inputs_skipped")
    lines.append(f"参考输入 {exact}；跳过 {len(skipped) if isinstance(skipped, list) else '未记录'}")
    return "<br>".join(lines)


def status(data):
    result = ["数据" + state(data.get("measurement_complete"), "完整", "不完整"),
              "诊断" + state(data.get("diagnostic"), "是", "否"),
              "运行" + state(data.get("run_ok"), "通过", "未通过")]
    if "process_exit_code" in data:
        code = data["process_exit_code"]
        result.append("退出码 " + (str(code) if type(code) is int else "未记录"))
    failures = data.get("failures_entire_log")
    result.append("失败记录 " + (str(len(failures)) if isinstance(failures, list) else "未记录"))
    reason = data.get("controller_failure")
    if isinstance(reason, str) and reason:
        result.append("停止原因 " + escape(reason))
    missing = get(data, "replay", "missing_gpu_feedback_samples")
    result.append("GPU 样本缺失 " + count(missing))
    return "<br>".join(result)


def rates(data):
    rendered = number(get(data, "rates", "host_rendered_slot_flag_fps"))
    pixel = number(get(data, "pixel_check", "different_outputs_per_second"))
    display = number(get(data, "display", "presented_per_second"))
    different = count(get(data, "pixel_check", "different_outputs"))
    compared = count(get(data, "pixel_check", "outputs_compared"))
    confirmed = count(get(data, "display", "confirmed"))
    unconfirmed = count(get(data, "display", "unconfirmed"))
    return (f"绘制标记 {rendered}<br>像素变化 {pixel}（{different}/{compared}）"
            f"<br>确认显示 {display}（确认 {confirmed}；未确认 {unconfirmed}）")


def waits(data):
    gpu = number(get(data, "replay", "gpu_feedback_ms_per_output"))
    worker = number(get(data, "replay", "worker_wait_ms_per_output"))
    cpu = number(data.get("gnm_cpu_ms_per_job"))
    readback = number(get(data, "pixel_check", "readback_and_compare_ms_per_output"))
    lines = [f"GPU 反馈 {gpu} ms/输出", f"worker 等待 {worker} ms/输出",
             f"CPU {cpu} ms/job", f"像素回读比较 {readback} ms/输出"]
    wait_data = data.get("result_waits")
    if isinstance(wait_data, dict) and isinstance(wait_data.get("reasons"), dict):
        reasons = wait_data["reasons"]
        detail = "、".join(f"{escape(name)} {number(get(value, 'ms_per_output'))}"
                           for name, value in sorted(reasons.items()) if isinstance(name, str))
        complete = state(wait_data.get("complete"), "完整", "不完整")
        lines.append(f"结果等待（{complete}，ms/输出） " + (detail or "记录为空"))
    else:
        lines.append("结果等待原因 未记录")
    return "<br>".join(lines)


def changes(previous, data):
    if previous is None:
        return "首条摘要"
    old_sha, new_sha = sha(previous), sha(data)
    if old_sha and new_sha:
        parts = ["程序 SHA " + ("相同" if old_sha == new_sha else "变化")]
    else:
        parts = ["程序 SHA 不全"]
    differing = []
    unknown = []
    for key, label, kind in CONDITIONS:
        if not condition_known(previous, key, kind) or not condition_known(data, key, kind):
            unknown.append(label)
        elif previous[key] != data[key]:
            differing.append(f"{label} {condition(previous, key, kind)}→{condition(data, key, kind)}")
    parts.extend(differing)
    old_window, new_window = relative_window(previous), relative_window(data)
    if old_window is None or new_window is None:
        unknown.append("相对窗口")
    elif old_window != new_window:
        differing.append("相对窗口变化")
        parts.append("相对窗口变化")
    for label, old, new, valid in (
        ("像素校验路径", get(previous, "pixel_check", "paths"), get(data, "pixel_check", "paths"),
         lambda x: isinstance(x, list) and len(x) == 1 and isinstance(x[0], str)),
        ("诊断标记", previous.get("diagnostic"), data.get("diagnostic"), lambda x: type(x) is bool),
        ("完整区间数", previous.get("expected_profile_windows"), data.get("expected_profile_windows"),
         lambda x: type(x) is int and x > 0),
        ("像素比较数", get(previous, "pixel_check", "outputs_compared"), get(data, "pixel_check", "outputs_compared"),
         lambda x: type(x) is int and x > 0),
    ):
        if not valid(old) or not valid(new):
            unknown.append(label)
        elif old != new:
            differing.append(label + "变化")
            parts.append(label + "变化")
    if (previous.get("measurement_complete") is not True or data.get("measurement_complete") is not True or
            previous.get("run_ok") is not True or data.get("run_ok") is not True):
        parts.append("存在不完整或未通过的运行，不宜直接比较")
    elif differing:
        parts.append("条件有差异，不宜直接比较")
    elif unknown:
        parts.append("条件未全记录，不宜直接比较")
    elif previous.get("reference_inputs_exact") is not True or data.get("reference_inputs_exact") is not True:
        parts.append("输入未精确匹配，不宜直接比较")
    elif previous.get("inputs_skipped") != [] or data.get("inputs_skipped") != []:
        parts.append("跳过输入未确认，不宜直接比较")
    else:
        parts.append("已记录条件相同，仅供观察；场景仍可能不同")
    return "<br>".join(parts)


def scan(root):
    records = []
    for path in sorted(root.glob("battle*/summary.json"), key=lambda p: natural_key(p.parent.name)):
        try:
            with path.open(encoding="utf-8") as stream:
                data = json.load(stream)
            if not isinstance(data, dict):
                raise ValueError("summary is not an object")
            records.append((path.parent.name, data, None))
        except (OSError, UnicodeError, ValueError) as exc:
            records.append((path.parent.name, None, type(exc).__name__))
    return records


def render(root, records):
    result = [MARKER, "# Mac 首战帧率账本", "",
              f"来源：`{escape(root)}/battle*/summary.json`；共 {len(records)} 份摘要，按批次自然排序。",
              "历史条件补充见 [迁移台账](" + str(DOC) + ")；批次备注仅适用于已记录的历史运行。", "",
              "- 每行是该摘要的观测值。‘未记录’不等于 0；‘未指定’表示摘要记录了空值，不推断实际默认值。",
              "- 完整性、诊断与通过状态照录各次摘要；早期脚本与现行判定可能不同。未通过不必然代表程序崩溃。",
              "- 绘制标记是带标记的输出速率；像素变化是逐输出像素比较，包含回读开销；确认显示来自有效 drawable 时间戳。这些指标不能互相替代，也不代表逻辑帧或唯一画面。",
              "- GPU 反馈、worker 等待、CPU 与结果等待可能重叠，不能相加。像素比较次数和显示确认数按各摘要原样列出。",
              "- 与上一条的版本和条件变化仅用于追溯；输入、工作量和场景可能不同，数字变化不能单独证明原因。", "",
              "| 批次 | 条件 | 状态 | 绘制 / 像素 / 显示（次/秒） | GPU、等待与 CPU | SHA-256 前缀 | 与上一条及历史备注 |",
              "| --- | --- | --- | --- | --- | --- | --- |"]
    previous = None
    for name, data, error in records:
        label = escape(name)
        if error:
            result.append(f"| {label} | 未记录 | 摘要无法读取：{escape(error)} | 未记录 | 未记录 | 未记录 | 不作比较 |")
            previous = None
            continue
        digest = sha(data)
        change = changes(previous, data)
        note = data.get("run_note")
        if isinstance(note, str) and note:
            change += "<br>" + escape(note)
        if name in HISTORY:
            change += "<br>" + HISTORY[name]
        result.append(f"| {label} | {conditions(data)} | {status(data)} | {rates(data)} | {waits(data)} | "
                      f"{digest[:12] if digest else '未记录'} | {change} |")
        previous = data
    if not records:
        result.extend(["", "未找到摘要文件。"])
    return "\n".join(result) + "\n"


def write_ledger(output, text):
    if output.is_symlink():
        raise ValueError("output must not be a symbolic link")
    if output.exists():
        with output.open(encoding="utf-8") as stream:
            if stream.readline().rstrip("\r\n") != MARKER:
                raise ValueError("existing output is not a generated ledger; it was not changed")
    if not output.parent.is_dir():
        raise ValueError("output parent directory does not exist")
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=output.parent,
                                         prefix=".mac-battle-ledger-", delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(text)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, output)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def refresh(root):
    output = root / "mac-battle-ledger.md"
    if root == DEFAULT_ROOT or output.is_file():
        write_ledger(output, render(root, scan(root)))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=DEFAULT_ROOT, help="directory containing battle*/summary.json")
    parser.add_argument("--output", type=Path, help="Markdown path (default: ROOT/mac-battle-ledger.md)")
    args = parser.parse_args(argv)
    root = args.root.expanduser().resolve()
    output = (args.output.expanduser().absolute() if args.output else root / "mac-battle-ledger.md")
    if not root.is_dir():
        parser.error("root directory does not exist: " + str(root))
    records = scan(root)
    try:
        write_ledger(output, render(root, records))
    except (OSError, UnicodeError, ValueError) as exc:
        parser.exit(1, "mac_battle_ledger: " + str(exc) + "\n")
    bad = sum(error is not None for _, _, error in records)
    print(f"已生成 {output}（摘要 {len(records)} 份，无法读取 {bad} 份）")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

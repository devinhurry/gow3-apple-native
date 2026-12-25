#!/usr/bin/env python3
"""Repeat the first Mac battle with an existing play-test; never build or launch it on import.

Example (all paths are supplied by the operator):
  python3 tests/mac_battle.py run --binary PLAY_TEST --rom ROM --shaders SHADERS \
      --pair PAIR_PLIST --bundle BUNDLE --run-dir NEW_DIRECTORY
  python3 tests/mac_battle.py analyze --log replay13.log

The pad sequence is transcribed from replay13.log. The first two attack presses
precede the large-DCB anchor used by mirror_actions.py, so they are initially
relative to the acknowledged OPENINGINT skip. If loading finishes earlier,
past presses are recorded as missed and later battle inputs still follow the
large-DCB anchor. Input acknowledgements and frame deviations are recorded.
GNM flip lines are submission notices, not display callbacks; they are only
used to arm the pad file and find the anchor.

Host drawn/output rates do not use image differences. Separately, benchmark
mode reports pixel-changing outputs and the cost of comparing them. Neither
metric proves unique game states or physical presentations.
"GPU" and worker waits are separate quantities and must not be added together.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import queue
import re
import signal
import statistics
import subprocess
import sys
import tempfile
import threading
import time

# replay13: intro acknowledgements at 1082, 1285, 1405, 1957; attacks at
# 2895 and 2905; first >=1 MB DCB after flip 1900 at 2911. Remaining frames
# are offsets from 2911, with buttons, hold, left X and left Y in that order.
PRELUDE = [(938, "8000", 3, 128, 128), (948, "8000", 3, 128, 128)]
PRELUDE_REFERENCE_OFFSETS = (-16, -6)
BATTLE = [
    (5, "1000", 3, 128, 128), (17, "8000", 4, 128, 128),
    (30, "8000", 4, 128, 128), (44, "8000", 5, 128, 128),
    (90, "0", 14, 240, 125), (101, "1000", 6, 128, 128),
    (113, "8000", 6, 128, 128), (121, "1000", 5, 128, 128),
    (129, "8000", 5, 128, 128), (139, "8000", 4, 128, 128),
    (150, "1000", 5, 128, 128), (159, "8000", 4, 128, 128),
    (169, "8000", 5, 128, 128), (181, "8000", 4, 128, 128),
    (270, "0", 75, 248, 128),
    (431, "8000", 3, 128, 128), (446, "8000", 3, 128, 128),
    (460, "1000", 3, 128, 128), (473, "8000", 4, 128, 128),
    (485, "8000", 4, 128, 128), (498, "8000", 5, 128, 128),
    (954, "8000", 4, 128, 128), (956, "8000", 4, 128, 128),
    (960, "1000", 5, 128, 128), (980, "8000", 5, 128, 128),
    (1000, "8000", 5, 128, 128), (1025, "0", 95, 250, 120),
    (1130, "8000", 5, 128, 128), (1142, "8000", 5, 128, 128),
    (1154, "1000", 7, 128, 128), (1169, "8000", 4, 128, 128),
    (1181, "8000", 4, 128, 128), (1193, "1000", 4, 128, 128),
    (1205, "8000", 7, 128, 128), (1240, "0", 90, 240, 125),
    (1340, "1000", 6, 128, 128), (1355, "8000", 6, 128, 128),
    (1370, "8000", 6, 128, 128),
]
INTRO = [(1082, "2000", 6, 128, 128), (203, "2000", 6, 128, 128),
         (120, "2000", 6, 128, 128), (552, "4000", 6, 128, 128)]
INTRO_REFERENCE_FRAMES = (1082, 1285, 1405, 1957)
WINDOW_START, WINDOW_END = 660, 1380  # anchor-relative, inclusive

FLIP = re.compile(r"^GNM flip (\d+) ")
SUBMIT = re.compile(r"^GNM submit \d+ dcb=\d+ bytes=(\d+)")
PAD = re.compile(r"^Pad at frame (\d+): buttons=([0-9a-fA-F]+) left=(\d+),(\d+) hold=(\d+)")
HOST = re.compile(r"^Host frame (\d+): rendered ([\d.]+) FPS, Metal output ([\d.]+)/s")
CORE_SPLIT = re.compile(r"^G3 core policy .*?\bsplit=(\d+)\b")
HOST_SPLIT = re.compile(r"Mac Metal 4 ready on (.+?), split threshold (\d+|upstream)\s*$")
PRESENTED = re.compile(r"^Mac presentation at (\d+): (\d+\.\d+)$")
PIXEL = re.compile(r"^Mac pixel check at (\d+): (\d+) different, (\d+) outputs, ([\d.]+) FPS distinct, ([\d.]+) ms readback per output")
REPLAY = re.compile(r"^Metal 4 replay at (\d+) \(60 outputs\): GPU ([\d.]+) ms, worker wait ([\d.]+) ms, ([\d.]+) passes, ([\d.]+) commits")
GEOMETRY = re.compile(r"^Metal 4 geometry ([\d.]+) draws, [\d.]+ folded clears, waits slot=([\d.]+) result=([\d.]+), missing GPU samples=(\d+)")
WAIT_LINE = re.compile(r"^Metal 4 result waits at (\d+) \(count/ms per output\)(.*)$")
WAIT_ITEM = re.compile(r"([A-Za-z_][\w-]*)=(\d+(?:\.\d+)?)/(\d+(?:\.\d+)?)$")
CPU = re.compile(r"^GNM worker CPU ([\d.]+) ms/job over last 60 submissions")
TEXTURES = re.compile(r"^Metal 4 sampled textures at (\d+): ([\d.]+) hits, ([\d.]+) uploads \(([\d.]+) MiB\), ([\d.]+) stale, ([\d.]+) untracked, ([\d.]+) evictions per output, ([\d.]+) MiB cached")
RESULT = re.compile(r"^Mobile result=(\d+).*?pending=(.*?) error=(.*)$")
FAIL = re.compile(r"GNM worker stopped:|Metal 4 .*failed:|System dialog needs interaction:|GNM geometry check|\bFATAL\b", re.I)


def anchor_from_lines(lines):
    """The same first-large-DCB landmark used by mirror_actions.py."""
    frame = 0
    for line in lines:
        match = FLIP.search(line)
        if match:
            frame = int(match.group(1))
        match = SUBMIT.search(line)
        if match and frame >= 1900 and int(match.group(1)) >= 1_000_000:
            return frame
    return None


def mean(items):
    items = list(items)
    return round(statistics.fmean(items), 3) if items else None


def expected_frames(anchor):
    """End frames of 60-output intervals wholly inside the battle window."""
    start, end = anchor + WINDOW_START, anchor + WINDOW_END
    first = ((start + 118) // 60) * 60
    return set(range(first, end + 1, 60))


RAW_OUTPUTS = re.compile(r"^Mac raw outputs at (\d+): (\d+) new, (\d+) total, (\d+) ns, (\d+) generated$")

EXACT_OUTPUT = re.compile(r"^Mac exact output (\d+): (\d+) ns, drawn=([01]), changed=([01]), generated=(\d+)$")


def exact_720_intervals(lines, first, last, raw):
    rows, duplicate = {}, False
    for line in lines:
        m = EXACT_OUTPUT.fullmatch(line.rstrip())
        if not m:
            continue
        frame, duration, drawn, changed, generated = map(int,m.groups())
        if first <= frame <= last:
            if frame in rows:
                duplicate=True
            rows[frame]=duration,drawn,changed,generated
    if duplicate or rows.keys()!=set(range(first,last+1)) or any(not x[0] or x[3] for x in rows.values()):
        return {"complete": False, "reason": "missing, repeated or malformed per-output records"}
    seq=[rows[n] for n in range(first,last+1)]
    if [sum(x[k] for x in seq) for k in range(3)]!=raw:
        return {"complete": False, "reason": "per-output and block records disagree"}
    # Between new production flags, include any repetitions; the first frame
    # cannot prove its preceding fresh event if it starts after a repetition.
    draw_times = []
    pending = 0
    seen = False
    for ns,drawn,_,_ in seq:
        pending+=ns
        if drawn:
            if seen:
                draw_times.append(pending)
            pending=0
            seen=True
    order=sorted(draw_times)
    pct=lambda p: round(order[max(1, math.ceil(p*len(order)))-1]/1e6,3)
    windows=[seq[i:i+60] for i in range(len(seq)-59)]
    return {"complete": bool(order), "new_draw_intervals":len(order),
            "new_draw_p50_ms":pct(.50) if order else None,
            "new_draw_p95_ms":pct(.95) if order else None,
            "new_draw_p99_ms":pct(.99) if order else None,
            "longest_new_draw_ms":round(max(order)/1e6,3) if order else None,
            "fraction_above_60fps_budget":round(sum(n*60>1_000_000_000 for n in order)/len(order),5) if order else None,
            "worst_sliding_60_output_new_draws_per_second":round(min(sum(x[1] for x in w)*1e9/sum(x[0] for x in w) for w in windows),3),
            "note":"new-draw intervals on the existing VideoOut producer, not physical presented frames"}


def raw_720_receipt(lines, anchor):
    """Separate exact rendered increments from changed pixels or drawable callbacks."""
    lines=list(lines)
    historical = sorted(expected_frames(anchor)) if anchor is not None else []
    frames = [*historical, historical[-1] + 60] if len(historical) == 11 else []
    rows, differences, duplicate = {}, {}, set()
    for line in lines:
        m = RAW_OUTPUTS.fullmatch(line.rstrip())
        if m:
            n, fresh, total, ns, generated = map(int, m.groups())
            if n in frames:
                if n in rows:
                    duplicate.add(n)
                rows[n] = fresh, total, ns, generated
        m = PIXEL.search(line)
        if m:
            n, different, count = map(int, m.groups()[:3])
            if n in frames:
                if n in differences:
                    duplicate.add(n)
                differences[n] = (different,count)
    notes = []
    if len(frames) != 12 or any(n not in rows for n in frames):
        notes.append("raw Metal/new-draw interval missing")
    if any(n not in differences for n in frames):
        notes.append("pixel interval missing")
    if duplicate:
        notes.append("duplicate source records")
    if any(total != 60 or fresh > total or ns <= 0 or generated for fresh,total,ns,generated in rows.values()):
        notes.append("invalid counts or generated frames")
    if any(count != 60 or different > count for different,count in differences.values()):
        notes.append("invalid pixel counts")
    if notes:
        return {"complete": False, "frames": frames, "rejections": notes}
    fresh = sum(j[0] for j in rows.values())
    elapsed = sum(j[2] for j in rows.values())
    different = sum(j[0] for j in differences.values())
    rates = [j[0]*1e9/j[2] for j in rows.values()]
    return {"complete": True, "frames": frames, "raw_new_game_draws": fresh, "metal_outputs":720,
            "generated":0, "pixel_changes":different, "elapsed_seconds":elapsed/1e9,
            "new_draws_per_second":round(fresh*1e9/elapsed,3),
            "slowest_60_output_new_draws_per_second":round(min(rates),3),
            "pixel_changes_per_second":round(different*1e9/elapsed,3),
            "precise_intervals":exact_720_intervals(lines,frames[0]-59,frames[-1],[elapsed,fresh,different]),
            "note":"guest novel-render flags and image comparisons; not physical presentation"}

def wait_statistics(records, expected):
    """Average only observed intervals; missing items in an observed line are zero."""
    valid = {frame: values for frame, values in records.items() if values is not None}
    reasons = None
    if valid:
        names = sorted({name for values in valid.values() for name in values})
        reasons = {name: {"count_per_output": mean(values.get(name, (0, 0))[0] for values in valid.values()),
                          "ms_per_output": mean(values.get(name, (0, 0))[1] for values in valid.values())}
                   for name in names}
    return {"windows": len(valid), "missing_windows": sorted(expected - valid.keys()),
            "invalid_windows": sorted(frame for frame, values in records.items() if values is None),
            "complete": bool(expected and valid.keys() == expected), "reasons": reasons}


def measurement_is_complete(result, anchor):
    """Require every expected interval, not just a matching total sample count."""
    if anchor is None:
        return False
    expected = expected_frames(anchor)
    replay = result.get("replay", {})
    texture = result.get("sampled_texture_cache") or {}
    pixels = result.get("pixel_check") or {}
    def covers(frames):
        return bool(expected and len(frames) == len(expected) and set(frames) == expected)
    recorded = (result.get("encoding") or {}).get("frames", [])
    if recorded and (result.get("encode_thread") == 0 or not covers(recorded)):
        return False
    if result.get("encode_thread") == 1 and not recorded:
        return False
    batches = result.get("submission_batches") or {}
    batch_frames = batches.get("frames", [])
    if batch_frames and not covers(batch_frames):
        return False
    if result.get("sub_merge") == 1 and not batch_frames:
        return False
    if result.get("sub_merge") == 0 and (batch_frames or batches.get("observed_frames")):
        return False
    return bool(result.get("valid_window") and covers(replay.get("frames", [])) and
                covers(replay.get("geometry_frames", [])) and replay.get("missing_gpu_feedback_samples") == 0 and
                result.get("gnm_cpu_ms_per_job") is not None and covers(texture.get("frames", [])) and
                covers(pixels.get("full_window_frames", [])) and pixels.get("outputs_compared") == 60 * len(expected) and
                result.get("result_waits", {}).get("complete"))


def presentation_statistics(lines, expected):
    """Bucket by callback delivery. Rate uses only positive drawable timestamps."""
    if not expected:
        return None
    start, end = min(expected)-59, max(expected)
    values = []
    for line in lines:
        match = PRESENTED.match(line)
        if match and start <= int(match[1]) <= end:
            values.append(float(match[2]))
    if not values:
        return None
    shown = sorted(value for value in values if value > 0)
    span = shown[-1] - shown[0] if shown else 0
    return {"callbacks": len(values), "confirmed": len(shown), "unconfirmed": len(values)-len(shown),
            "presented_per_second": round((len(shown)-1)/span, 3) if span else None,
            "note": "Drawable callbacks delivered during the sampled outputs. Display events may repeat images."}


def segment_statistics(lines, expected):
    """Align counter samples to submission notices, never to late callback arrival."""
    if not expected or not any("[gpuprof] F" in line for line in lines):
        return None
    # The pin and parser ship with the renderer. Use its unmodified format
    # and reject gaps where either neighbouring timestamp was dropped.
    import runpy
    tools = Path(__file__).resolve().parents[1] / "packaging/ios/third_party/nxnative/dm/tools"
    jobs, _ = runpy.run_path(str(tools / "gpuprof.py"))["parse"](lines)
    begin, end = min(expected)-59, max(expected)
    submit = re.compile(r"^GNM submit (\d+) ")
    flip = 0
    window = set()
    for line in lines:
        if match := FLIP.search(line):
            flip = int(match[1])
        if begin <= flip <= end and (match := submit.match(line)):
            window.add(int(match[1]))
    after_depth, later = [], []
    for job, encoders in jobs.items():
        if job not in window:
            continue
        for a, b in zip(encoders, encoders[1:]):
            if a.idx+1 != b.idx or b.seg != a.seg+1:
                continue
            # This is a gap on the replay queue. Other GPU queues can run
            # concurrently, and relaxed Metal timestamps can overlap.
            ms = (b.start-a.start-a.us)/1000
            if a.seg:
                later.append(ms)
            elif (a.kind == "R" and not a.cfmt and a.dfmt == 260 and
                  (a.w, a.h) == (1280, 720) and a.draws >= 128):
                after_depth.append(ms)

    def pack(values):
        return {"samples": len(values), "median_ms": round(statistics.median(values), 3) if values else None}

    return {"after_initial_depth": pack(after_depth), "later_boundaries": pack(later)}


RECORD = re.compile(r"^Metal 4 record at (\d+): ([\d.]+) calls, ([\d.]+) ms encode CPU, "
                    r"([\d.]+) ms drain, ([\d.]+) drains, ([\d.]+) backpressure stalls per output")
BATCHES = re.compile(r"^Metal 4 batches at (\d+): (\d+(?:\.\d+)?) buffers, "
                     r"(\d+(?:\.\d+)?) commits, (\d+(?:\.\d+)?) saved, "
                     r"(\d+(?:\.\d+)?) held per output$")


def pass_split_policy(lines):
    """Distinguish the host setting from the value cached by Replay at startup."""
    actual = next((int(m[1]) for line in lines if (m := CORE_SPLIT.match(line))), None)
    host = next((m for line in lines if (m := HOST_SPLIT.search(line))), None)
    requested = int(host[2]) if host and host[2] != "upstream" else None
    # Older Mac executables only reported the host setting.
    match = actual == requested if actual is not None and requested is not None else None
    return {"device": host[1] if host else None, "host": requested, "effective": actual, "match": match}


def summarize(lines, anchor=None):
    """Analyze complete intervals inside the selected battle; keep failure scope explicit."""
    lines = list(lines)
    if anchor is None:
        anchor = anchor_from_lines(lines)
    if anchor is None:
        return {"anchor": None, "failures": ["battle anchor not observed"], "valid_window": False}
    start, end = anchor + WINDOW_START, anchor + WINDOW_END
    expected = expected_frames(anchor)
    replay, geometry, textures, cpu = [], [], [], []
    replay_frames, geometry_frames, texture_frames, pixel_full_frames = [], [], [], []
    wait_records = {}
    recorded, batches, observed_batch_frames = [], [], []
    pixel_paths = set()
    previous_host = previous_cpu_frame = None
    host_count = host_seconds = host_drawn = 0.0
    pixel_count = pixel_outputs = pixel_seconds = pixel_readback_ms = 0.0
    host_intervals = {}
    frame = profile_frame = 0
    failures, pads, mobile_result = [], [], None
    policy = pass_split_policy(lines)
    if policy["match"] is False:
        failures.append({"last_flip_notice": 0,
                         "message": f"Pass split mismatch: host={policy['host']} replay={policy['effective']}"})
    for line in lines:
        if line.startswith("Mac pixel comparison path: "):
            pixel_paths.add(line.split(": ", 1)[1].strip())
        m = FLIP.search(line)
        if m:
            frame = int(m.group(1))
        m = PAD.search(line)
        if m:
            pads.append({"frame": int(m.group(1)), "buttons": m.group(2).lower(),
                         "left": [int(m.group(3)), int(m.group(4))], "hold": int(m.group(5))})
        m = HOST.search(line)
        if m:
            host_frame, drawn, rate = int(m.group(1)), float(m.group(2)), float(m.group(3))
            if previous_host is not None and rate > 0 and host_frame > previous_host:
                host_intervals[host_frame] = (previous_host, (host_frame - previous_host) / rate)
            # A Host line covers the time since the preceding Host line. Only
            # use an entire interval; never attribute its intro part to battle.
            if previous_host is not None and previous_host + 1 >= start and host_frame <= end and rate > 0:
                count = host_frame - previous_host
                if count > 0:
                    seconds = count / rate
                    host_count += count
                    host_seconds += seconds
                    host_drawn += drawn * seconds
            previous_host = host_frame
        m = PIXEL.search(line)
        if m:
            n, different, count = map(int, m.groups()[:3])
            interval = host_intervals.get(n)
            if (interval and interval[0] + 1 >= start and n <= end and
                    n - interval[0] == count and count > 0):
                pixel_count += different
                pixel_outputs += count
                pixel_seconds += interval[1]
                pixel_readback_ms += float(m.group(5)) * count
                if count == 60 and n in expected:
                    pixel_full_frames.append(n)
        m = REPLAY.search(line)
        if m:
            n = int(m.group(1))
            profile_frame = max(profile_frame, n)
            if n - 59 >= start and n <= end:
                replay.append(tuple(map(float, m.groups()[1:])))
                replay_frames.append(n)
        m = RECORD.search(line)
        if m and int(m.group(1)) in expected:
            recorded.append(tuple(map(float, m.groups())))
        m = BATCHES.search(line)
        if m:
            n = int(m.group(1))
            observed_batch_frames.append(n)
            if n in expected:
                batches.append((n, *map(float, m.groups()[1:])))
        m = GEOMETRY.search(line)
        if m and profile_frame - 59 >= start and profile_frame <= end:
            geometry.append((float(m.group(1)), float(m.group(2)), float(m.group(3)), int(m.group(4))))
            geometry_frames.append(profile_frame)
        m = TEXTURES.search(line)
        if m and int(m.group(1)) - 59 >= start and int(m.group(1)) <= end:
            textures.append(tuple(map(float, m.groups()[1:])))
            texture_frames.append(int(m.group(1)))
        m = WAIT_LINE.search(line)
        if m and int(m.group(1)) in expected:
            n, fields = int(m.group(1)), m.group(2).split()
            values = {}
            for field in fields:
                item = WAIT_ITEM.fullmatch(field)
                if not item or item.group(1) in values:
                    values = None
                    break
                values[item.group(1)] = (float(item.group(2)), float(item.group(3)))
            # Duplicate or malformed records cannot prove that window's data.
            wait_records[n] = values if n not in wait_records else None
        m = CPU.search(line)
        if m:
            # CPU samples span the previous 60 jobs, a different window from
            # outputs. Include only when both reporting boundaries are inside.
            if previous_cpu_frame is not None and previous_cpu_frame >= start and frame <= end:
                cpu.append(float(m.group(1)))
            previous_cpu_frame = frame
        m = RESULT.search(line)
        if m:
            mobile_result = {"code": int(m.group(1)), "pending": m.group(2), "error": m.group(3)}
            if m.group(3) or (m.group(2) and m.group(2) != "End of bounded run"):
                failures.append({"last_flip_notice": frame, "message": line.strip()})
        elif FAIL.search(line):
            failures.append({"last_flip_notice": frame, "message": line.strip()})
    texture = None
    if textures:
        hits = sum(x[0] for x in textures)
        misses = sum(x[1] for x in textures)  # log labels _misses as "uploads"
        texture = {"hits_per_output": mean(x[0] for x in textures),
                   "misses_per_output": mean(x[1] for x in textures),
                   "hit_fraction": round(hits / (hits + misses), 4) if hits + misses else None,
                   "uploaded_mib_per_output": mean(x[2] for x in textures),
                   "stale_per_output": mean(x[3] for x in textures),
                   "untracked_per_output": mean(x[4] for x in textures),
                   "evictions_per_output": mean(x[5] for x in textures),
                   "cached_mib": mean(x[6] for x in textures), "windows": len(textures), "frames": texture_frames}
    return {"anchor": anchor, "pass_split_policy": policy,
            "window": {"first_output": start, "last_output": end,
            "complete": profile_frame >= end},
            "rates": {"host_rendered_slot_flag_fps": round(host_drawn / host_seconds, 3) if host_seconds else None,
                      "metal_output_per_second": round(host_count / host_seconds, 3) if host_seconds else None,
                      "sample_seconds": round(host_seconds, 3),
                      "note": "host flag and Metal outputs, not unique images or physical display FPS"},
            "pixel_check": {"paths": sorted(pixel_paths),
                            "different_outputs_per_second": round(pixel_count / pixel_seconds, 3) if pixel_seconds else None,
                            "different_outputs": int(pixel_count), "outputs_compared": int(pixel_outputs),
                            "full_window_frames": pixel_full_frames,
                            "readback_and_compare_ms_per_output": round(pixel_readback_ms / pixel_outputs, 3) if pixel_outputs else None,
                            "note": "pixel differences are not game-draw FPS; comparison overhead is included in the measured run"},
            "display": presentation_statistics(lines, expected),
            "raw_720": raw_720_receipt(lines,anchor),
            "replay": {"gpu_feedback_ms_per_output": mean(x[0] for x in replay),
                       "worker_wait_ms_per_output": mean(x[1] for x in replay),
                       "passes_per_output": mean(x[2] for x in replay),
                       "commits_per_output": mean(x[3] for x in replay),
                       "draws_per_output": mean(x[0] for x in geometry),
                       "wait_slot_calls_per_output": mean(x[1] for x in geometry),
                       "wait_result_calls_per_output": mean(x[2] for x in geometry),
                       "missing_gpu_feedback_samples": sum(x[3] for x in geometry) if geometry else None,
                       "geometry_windows": len(geometry), "geometry_frames": geometry_frames,
                       "windows": len(replay), "frames": replay_frames},
            "result_waits": wait_statistics(wait_records, expected),
            "segment_intervals": segment_statistics(lines, expected),
            "encoding": {"frames": [int(r[0]) for r in recorded],
                         **{key: mean(r[i] for r in recorded) for i, key in enumerate((
                             "calls", "cpu_ms", "drain_ms", "drains", "backpressure_stalls"), 1)}},
            "submission_batches": {"frames": [r[0] for r in batches],
                                   "observed_frames": observed_batch_frames,
                                   **{key: mean(r[i] for r in batches) for i, key in enumerate((
                                       "buffers_per_output", "commits_per_output", "saved_per_output",
                                       "held_per_output"), 1)}},
            "gnm_cpu_ms_per_job": mean(cpu), "gnm_cpu_windows": len(cpu),
            "sampled_texture_cache": texture, "input_acknowledgements": pads,
            "failures_entire_log": failures, "mobile_result": mobile_result,
            "valid_window": bool(profile_frame >= end and replay and host_seconds)}


def write_pad(directory, command):
    """Publish one whole pad.txt without overwriting an unconsumed command."""
    pad = directory / "pad.txt"
    fd, temporary = tempfile.mkstemp(prefix=".pad-", dir=directory)
    try:
        with os.fdopen(fd, "w", encoding="ascii") as f:
            f.write(command + "\n")
        try:
            os.link(temporary, pad)  # atomic and fails if the previous pad is pending
            return True
        except FileExistsError:
            return False
    finally:
        os.unlink(temporary)


class OpeningPhaseGate:
    """Verified fresh-opening prerequisite, not evidence of menu acceptance."""
    PREF_THREAD = re.compile(r"^Runtime: guest thread 'LoadUnlocksPrefs' created \(stack=\d+, prio=\d+\)$")
    PREF_MOUNT = "Runtime: save data 'USERDATA' mounted at /savedata0 (existing, read-only)"
    JOB = re.compile(r"^GNM submit (\d+) dcb=(\d+) bytes=(\d+)$")
    DONE = re.compile(r"^GNM done (\d+) words=(\d+) ok$")
    TRANSITION = ((1, 1080), (3, 17824), (3, 15888))

    def __init__(self):
        self.thread = False
        self.mounted = False
        self.jobs = []
        self.received = set()
        self.title_jobs = {}
        self.title_done = set()
        self.ready_at = None
        self.blocked = None

    def feed(self, line, frame):
        line = line.rstrip("\r\n")
        if self.blocked or self.ready_at is not None:
            return
        if self.PREF_THREAD.fullmatch(line):
            self.thread = True
        if line == self.PREF_MOUNT:
            if not self.thread:
                self.blocked = "prefs-mount-without-thread"
            else:
                self.mounted = True
            return
        if line.startswith("Starting video stream ") and ("OPENINGCREDITS.XVAG" in line or "OPENINGINT.XVAG" in line):
            self.blocked = "movie-started-before-fresh-title"
            return
        if not self.mounted:
            return
        m = self.JOB.fullmatch(line)
        if m:
            job, buffers, count = map(int, m.groups())
            if len(self.jobs) < len(self.TRANSITION):
                if self.jobs and job!=self.jobs[-1][0]+1:
                    self.blocked = "nonconsecutive-title-transition"
                elif (buffers,count)!=self.TRANSITION[len(self.jobs)]:
                    self.blocked = "wrong-title-transition"
                else:
                    self.jobs.append((job,count//4))
            elif buffers in (41,42) and all(v[0]!=buffers for v in self.title_jobs.values()) and len(self.title_jobs)<2:
                self.title_jobs[job] = (buffers, count//4)
            return
        m = self.DONE.fullmatch(line)
        if m:
            job, words = map(int, m.groups())
            if (job,words) in self.jobs:
                self.received.add(job)
            if job in self.title_jobs and self.title_jobs[job][1]==words:
                self.title_done.add(job)
            if len(self.received)==len(self.TRANSITION) and len(self.title_done)==2:
                self.ready_at = frame

    def receipt(self):
        return {"ready_at_guest_flip": self.ready_at, "blocked": self.blocked,
                "prefs_mounted": self.mounted, "transition_submitted": len(self.jobs),
                "transition_completed": len(self.received), "title_jobs_completed": len(self.title_done)}


def observed_intro_may_extend(control, intro_stream, intro_file):
    return (intro_stream and intro_file and control.stage>=3 and
            [v["phase"] for v in control.menu_evidence]==["new-game","difficulty"])


class ObservedMenuHold:
    """Only the spawned offscreen test process may be paused."""
    def __init__(self):
        self.until = 0.0
        self.used = set()

    def begin(self, proc, number, now):
        if self.until or number in self.used or len(self.used)>=3 or proc.poll() is not None:
            return
        proc.send_signal(signal.SIGSTOP)
        self.used.add(number)
        self.until = now+12.0

    def resume(self, proc):
        if self.until and proc.poll() is None:
            proc.send_signal(signal.SIGCONT)
        self.until = 0.0

    def tick(self, proc, now, confirmed=False):
        if self.until and (confirmed or now>=self.until):
            self.resume(proc)


class Controller:
    def __init__(self, directory, tolerance=0, *, credits_movie=False, opening_phase_gate=False, shadow_menu_observe=False):
        self.credits_movie = credits_movie
        self.shadow_menu_observe = shadow_menu_observe
        self.menu_picture = None
        self.menu_evidence = []
        self.opening_phase = OpeningPhaseGate() if opening_phase_gate else None
        self.credits_skipped = False
        self.directory, self.tolerance = directory, tolerance
        self.frame = 0
        self.credits = self.opening = False
        self.stage = 0
        self.previous = self.skip = self.anchor = None
        self.pending = None
        self.pre = self.battle = 0
        self.error = None
        self.issued = []
        self.skipped = []
        self.cancel_remaining_prelude = False

    def skip_prelude_from(self, first):
        for index in range(first, len(PRELUDE)):
            offset = PRELUDE_REFERENCE_OFFSETS[index]
            self.skipped.append({"phase": "prelude", "reference_offset": offset,
                                 "reference_frame": self.anchor + offset,
                                 "reason": "battle anchor arrived before this pre-anchor input"})
        self.pre = len(PRELUDE)

    def action(self):
        if self.stage < 4:
            if self.stage == 0 and self.opening_phase and self.opening_phase.ready_at is None:
                return None
            offset, *command = INTRO[self.stage]
            if self.stage == 1 and not self.credits or self.stage == 3 and not self.opening:
                return None
            target = offset if self.stage == 0 else self.previous + offset
            # The full data set plays an extra movie before the menu. The
            # first Circle dismisses it. Wait for a fresh menu input window.
            if self.stage == 1 and self.credits_movie and not self.credits_skipped:
                return (target, command, "credits")
            return (target, command, "intro")
        if self.pre < len(PRELUDE):
            offset, *command = PRELUDE[self.pre]
            return (self.skip + offset, command, "prelude")
        if self.anchor is not None and self.battle < len(BATTLE):
            offset, *command = BATTLE[self.battle]
            return (self.anchor + offset, command, "battle")
        return None

    def feed(self, line):
        if self.error:
            return
        self.credits |= "OPENINGCREDITS" in line
        self.opening |= "OPENINGINT" in line
        m = FLIP.search(line)
        if m:
            self.frame = int(m.group(1))
        if self.stage == 0 and self.opening_phase:
            self.opening_phase.feed(line,self.frame)
        m = SUBMIT.search(line)
        if (m and self.anchor is None and self.frame >= 1900 and int(m.group(1)) >= 1_000_000 and
            (not self.shadow_menu_observe or (self.stage==4 and self.skip is not None))):
            self.anchor = self.frame
            if self.pre < len(PRELUDE):
                # A command already visible to the guest cannot be safely
                # retracted. Let it acknowledge, then discard remaining past
                # presses. Never delay the anchor-relative battle schedule to
                # replay them at a different point in the fight.
                if self.pending and self.pending[2] == "prelude":
                    self.cancel_remaining_prelude = True
                else:
                    self.skip_prelude_from(self.pre)
        m = PAD.search(line)
        if m:
            if not self.pending:
                self.error = "unexpected pad acknowledgement"
                return
            target, (buttons, hold, x, y), phase = self.pending
            actual = int(m.group(1))
            observed = (int(m.group(2), 16), int(m.group(5)), int(m.group(3)), int(m.group(4)))
            expected = (int(buttons, 16), hold, x, y)
            if observed != expected:
                self.error = f"pad mismatch: expected {expected}, observed frame {actual} {observed}"
                return
            entry = {"phase": phase, "target": target, "actual": actual,
                     "deviation_from_target": actual - target, "command": list(expected)}
            if phase == "intro":
                entry["reference_frame"] = INTRO_REFERENCE_FRAMES[self.stage]
                entry["deviation_from_reference"] = actual - entry["reference_frame"]
            elif phase == "prelude":
                entry["reference_offset"] = PRELUDE_REFERENCE_OFFSETS[self.pre]
            elif phase == "battle":
                entry["reference_offset"] = BATTLE[self.battle][0]
            self.issued.append(entry)
            self.pending = None
            if phase == "credits":
                self.credits_skipped = True
                self.previous = actual
            elif phase == "intro":
                self.previous = actual
                self.stage += 1
                if self.stage == 4:
                    self.skip = actual
            elif phase == "prelude":
                self.pre += 1
                if self.cancel_remaining_prelude:
                    self.skip_prelude_from(self.pre)
            else:
                self.battle += 1
        picture = re.fullmatch(r"shadow-menu-picture id=(\d+) output=(\d+)\s*",line)
        if self.shadow_menu_observe and picture:
            number, output = map(int,picture.groups())
            if 1 <= number <= 12:
                self.menu_picture = (number,output)
        action = self.action()
        if action and not self.pending and self.frame >= action[0] - 1:
            if self.shadow_menu_observe and self.stage in (1,2) and action[2]=="intro":
                # Explicit operator observation, not a title/time/DCB guess.
                # Acknowledgement references this run's actual snapshot ID.
                if not self.menu_picture:
                    return
                number, _ = self.menu_picture
                path = self.directory / "shadow-menu-confirm.request"
                try:
                    value = path.read_text(encoding="ascii").strip()
                    path.unlink()
                except (OSError, UnicodeError):
                    return
                phase = "new-game" if self.stage==1 else "difficulty"
                if value != f"{number} {phase}" or any(r["picture"]==number for r in self.menu_evidence):
                    return
                self.menu_evidence.append({"picture":number,"phase":phase})

            target, (buttons, hold, x, y), phase = action
            if write_pad(self.directory, f"{buttons} {hold} {x} {y} 128 128"):
                self.pending = action


def binary_supports_no_auto_capture(binary):
    # The legacy harness always captures frame 1, even with interval=0. Newer
    # harnesses advertise the explicit no-automatic-capture environment key.
    with open(binary, "rb") as f:
        tail = b""
        while chunk := f.read(1024 * 1024):
            if b"G3_BENCH_NO_AUTO_CAPTURE" in tail + chunk:
                return True
            tail = chunk[-64:]
    return False


def benchmark_environment(user, directory):
    # In particular, inherited pad replay/record or shader capture settings
    # would add input or write artifacts outside the requested directory.
    prefixes = ("G3_", "GOW3_", "PS4_GNM_", "DM_", "DYLD_")
    env = {key: value for key, value in os.environ.items() if not key.startswith(prefixes)}
    env.update(G3_GNM_TRACE="1", G3_METAL_STATS="1", G3_CAPTURE_INTERVAL="0",
               G3_BENCH_NO_AUTO_CAPTURE="1", GOW3_GPU_USER_DIR=str(user), TMPDIR=str(directory))
    return env


USAGE_MODE = re.compile(r"^G3 texuse mode requested=([a-z-]+) actual=([a-z-]+) reason=([A-Za-z0-9-]+) apple5=([01])$")
USAGE_STATS = re.compile(r"^G3 texuse stats ((?:[a-z_]+=\d+ ?)+)$")


def texture_usage_records(lines):
    mode, stats, diagnostic_count = [], None, 0
    for line in lines:
        if match := USAGE_MODE.match(line.strip()):
            requested, actual, reason, apple5 = match.groups()
            mode.append(dict(requested=requested, actual=actual, reason=reason, apple5=apple5=="1"))
        elif match := USAGE_STATS.match(line):
            stats = {parts[0]: int(parts[1]) for part in match[1].split() if (parts:=part.split("="))}
        elif line.startswith("G3 texuse alloc "):
            diagnostic_count += 1
    return {"selection": mode[0] if len(mode)==1 else None, "counters":stats,
            "selection_records":len(mode), "allocation_diagnostics":diagnostic_count}


def file_sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


PS4_NATIVE_EXPERIMENT = {
    "index-range": "G3_INDEX_RANGE_MEMO", "index-stats": "G3_INDEX_RANGE_STATS",
    "gpu-detile": "G3_MATERIAL_GPU_DETILE", "detile-stats": "G3_MATERIAL_DETILE_STATS",
    "copy-chain": "G3_PS4_COPY_CHAIN", "compute-pair": "G3_PS4_COMPUTE_PAIR",
}


def run(args):
    opening_gate=getattr(args,"shadow_opening_phase_gate",False)
    menu_observe=getattr(args,"shadow_menu_observe",False)
    if menu_observe and not (opening_gate and getattr(args,"shadow_relative_census",False)):
        raise ValueError("Menu observation requires the fresh relative shadow scout")
    if opening_gate and not args.credits_movie:
        raise ValueError("The opening phase gate requires the known fresh full-volume credits route")
    binary, rom, shaders, pair, bundle = [Path(x).resolve() for x in
                                         (args.binary, args.rom, args.shaders, args.pair, args.bundle)]
    for p in (binary, rom, shaders, pair):
        if not p.is_file():
            raise ValueError(f"missing file: {p}")
    if not bundle.is_dir():
        raise ValueError(f"missing bundle directory: {bundle}")
    if not binary_supports_no_auto_capture(binary):
        raise ValueError("play-test always takes an initial screenshot; use a binary with G3_BENCH_NO_AUTO_CAPTURE support")
    directory = Path(args.run_dir).resolve()
    directory.mkdir(parents=True, exist_ok=True)
    if any(directory.iterdir()):
        raise ValueError("run directory must be empty; existing data was not changed")
    user = directory / "User"
    user.mkdir()
    env = benchmark_environment(user, directory)
    for name in getattr(args, "ps4_native_feature", ()):
        env[PS4_NATIVE_EXPERIMENT[name]] = "1"
    if args.texture_usage is not None:
        env["G3_TEXTURE_USAGE"] = args.texture_usage
    if args.trace_texture_usage:
        env["G3_TEXTURE_USAGE_TRACE"] = "1"
    if args.window:
        env['G3_MAC_WINDOW'] = '1'
    shadow_relative=getattr(args,"shadow_relative_census",False)
    if shadow_relative:
        if args.window or args.capture_end or args.texture_readback or not 0 < args.timeout <= 260:
            raise ValueError("Relative shadow scout requires bounded headless/no-readback mode")
        env.update(G3_SHADOW_FEET_CENSUS="1",G3_SHADOW_SCOUT_RELATIVE="1",G3_HOST_FRAMES="4005")
    if menu_observe: env.update(G3_SHADOW_MENU_OBSERVE="1",G3_HOST_FRAMES="4500")
    shadow_anchor_written=False

    if args.batch_query_post:
        env['G3_BATCH_QUERY_POST'] = '1'
    if args.optimize_materials:
        env['G3_OPTIMIZE_MATERIALS'] = '1'
    if args.exact_query_spans:
        env['G3_EXACT_QUERY_SPANS'] = '1'
    if args.trace_query_spans:
        env['G3_TRACE_QUERY_SPANS'] = '1'
    if args.encode_thread is not None:
        env["DM_NVN_ENC_THREAD"] = str(args.encode_thread)
    if args.sub_merge is not None:
        env["DM_NVN_SUB_MERGE"] = str(args.sub_merge)
    if args.cut_busy is not None:
        env['DM_NVN_CUT_BUSY'] = str(args.cut_busy)
    if args.pass_split is not None:
        env['DM_NVN_PASS_SPLIT'] = str(args.pass_split)
    if args.texture_readback:
        env["G3_BENCH_TEXTURE_READBACK"] = "1"
    if args.single_sample:
        env['GOW3_NO_MSAA'] = '1'
    if args.capture_missing:
        env['G3_CAPTURE_MISSING'] = '1'
    if args.gpu_every:
        env["DM_NVN_GPUPROF"] = f"every:{args.gpu_every}"
    command = [str(binary), str(rom), str(shaders), str(pair), str(bundle), str(user)]
    control = Controller(directory, args.frame_tolerance, credits_movie=args.credits_movie,
                         opening_phase_gate=opening_gate, shadow_menu_observe=menu_observe)
    started = time.monotonic()
    messages = queue.Queue()
    end_requested = False
    menu_hold=ObservedMenuHold()
    intro_stream=intro_file=extended=False
    reason = None
    proc = subprocess.Popen(command, cwd=directory, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace", bufsize=1)

    def read_output():
        for line in proc.stdout:
            messages.put(line)
        messages.put(None)

    reader = threading.Thread(target=read_output, daemon=True)
    reader.start()
    with (directory / "play.log").open("w", encoding="utf-8") as log:
        try:
            while True:
                if time.monotonic() - started > args.timeout:
                    reason = "timeout"
                    break
                try:
                    line = messages.get(timeout=0.1)
                except queue.Empty:
                    if proc.poll() is not None:
                        break
                    if menu_hold.until:
                        before=len(control.menu_evidence)
                        control.feed("")
                        menu_hold.tick(proc,time.monotonic(),confirmed=len(control.menu_evidence)>before)
                    continue
                if line is None:
                    break
                log.write(line)
                before=len(control.menu_evidence)
                control.feed(line)
                if menu_observe:
                    if control.menu_picture and line.startswith("shadow-menu-picture "):
                        try:
                            (directory/"shadow-menu-hold.request").unlink()
                        except FileNotFoundError:
                            pass
                        else:
                            menu_hold.begin(proc,control.menu_picture[0],time.monotonic())
                    menu_hold.tick(proc,time.monotonic(),confirmed=len(control.menu_evidence)>before)
                    intro_stream |= line.startswith("Starting video stream /app0/EXEC/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG ")
                    intro_file |= bool(re.fullmatch(r"opening-io mono_ns=\d+ member=2 op=open fd=\d+ off=0 wanted=0 rc=\d+ truncated=0\s*",line))
                    if not extended and observed_intro_may_extend(control,intro_stream,intro_file):
                        (directory/"shadow-observed-openingint.extend").touch()
                        extended=True
                        log.write("shadow-observed-extension approved=1 reason=both-menus-and-real-intro\n")
                if shadow_relative and not shadow_anchor_written and control.anchor is not None and not control.error:
                    stamp=directory/"g3-shadow-battle-anchor.tmp"
                    stamp.write_text(f"{control.anchor}\n",encoding="ascii")
                    stamp.replace(directory/"g3-shadow-battle-anchor.txt")
                    shadow_anchor_written=True
                if control.error:
                    reason = control.error
                    break
                if FAIL.search(line):
                    reason = "play-test reported a failure"
                    break
                if line.startswith("Metal 4 output ") and not end_requested:
                    reason = "unexpected automatic screenshot: no-capture contract not honored"
                    break
                m = REPLAY.search(line)
                if (m and control.anchor is not None and int(m.group(1)) >= control.anchor + WINDOW_END
                        and not end_requested):
                    if control.pending or control.battle != len(BATTLE):
                        reason = "battle input sequence incomplete at end of window"
                        break
                    # The helper already understands these local control files.
                    # Only pad.txt carries gameplay input.
                    if args.capture_end:
                        (directory / "snapshot").touch()
                    (directory / "finish").touch()
                    end_requested = True
        finally:
            menu_hold.resume(proc)
            if proc.poll() is None and not end_requested:
                proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
            reader.join(timeout=5)
            while True:
                try:
                    line = messages.get_nowait()
                except queue.Empty:
                    break
                if line is not None:
                    log.write(line)
    with (directory / "play.log").open(encoding="utf-8", errors="replace") as f:
        result = summarize(f, control.anchor)
    captures = sorted(p.name for p in directory.glob("frame-*.png"))
    if control.anchor is not None:
        for event in control.issued:
            if "reference_offset" in event:
                event["reference_frame"] = control.anchor + event["reference_offset"]
                event["deviation_from_reference"] = event["actual"] - event["reference_frame"]
    with (directory / "play.log").open(encoding="utf-8", errors="replace") as f:
        texture_stats=texture_usage_records(f)
    usage_selection=texture_stats["selection"] or {}
    usage_ok=args.texture_usage is None or (usage_selection.get("requested")==args.texture_usage and
        usage_selection.get("actual")==args.texture_usage and usage_selection.get("reason")=="none")
    if menu_observe:
        result["observed_title_controls"] = control.menu_evidence
        result["menu_holds"] = sorted(menu_hold.used)
        result["observed_openingint_extended"] = extended
    if control.opening_phase:
        result["opening_phase_gate"] = control.opening_phase.receipt()
    result.update({"credits_movie": args.credits_movie, "rom_bytes": rom.stat().st_size, "run_note": args.note,
                   "texture_usage_requested": args.texture_usage,
                   "texture_usage_actual": usage_selection.get("actual"),
                   "texture_usage_ok": usage_ok, "texture_usage_stats":texture_stats,
                   "trace_texture_usage":args.trace_texture_usage,
                   "gpu_encoder_sample_period": args.gpu_every, "encode_thread": args.encode_thread,
                   "sub_merge": args.sub_merge,
                   "diagnostic": bool(args.trace_texture_usage or args.gpu_every or args.capture_missing or args.cut_busy is not None
                                      or args.pass_split is not None or args.encode_thread is not None
                                      or args.sub_merge is not None),
                   "capture_missing": args.capture_missing, "single_sample": args.single_sample,
                   "batch_query_post": args.batch_query_post,
                   "optimize_materials": args.optimize_materials,
                   "exact_query_spans": args.exact_query_spans, "trace_query_spans": args.trace_query_spans,
                   "window_requested": args.window, "cut_busy": args.cut_busy, "pass_split": args.pass_split,
                   "process_exit_code": proc.returncode, "controller_failure": reason,
                   "inputs_sent": control.issued, "capture_end_requested": args.capture_end,
                   "inputs_skipped": control.skipped,
                   "reference_inputs_exact": bool(not control.skipped and control.anchor is not None and
                       control.stage == 4 and control.battle == len(BATTLE) and control.pending is None and
                       all(event.get("deviation_from_reference", event["deviation_from_target"]) == 0
                           for event in control.issued)),
                   "reference_inputs_within_tolerance": bool(not control.skipped and control.anchor is not None and
                       control.stage == 4 and control.battle == len(BATTLE) and control.pending is None and
                       all(abs(event.get("deviation_from_reference", event["deviation_from_target"])) <= args.frame_tolerance
                           for event in control.issued)),
                   "captures": captures,
                   "frame_tolerance": args.frame_tolerance,
                   "trace_enabled": True, "elapsed_seconds": round(time.monotonic()-started, 3),
                   "binary_sha256": file_sha256(binary),
                   "ps4_native_feature": list(getattr(args, "ps4_native_feature", ()))})
    result["expected_profile_windows"] = len(expected_frames(control.anchor)) if control.anchor is not None else 0
    result["measurement_complete"] = measurement_is_complete(result, control.anchor)
    result["run_ok"] = bool(usage_ok and end_requested and proc.returncode == 0 and not reason and
                            result["measurement_complete"] and result.get("mobile_result") and
                            len(captures) == (1 if args.capture_end else 0) and
                            not result.get("failures_entire_log") and
                            (not args.window or (result.get("display") or {}).get("presented_per_second")))
    # Separate experimentally verified allocation from the existing general run/status flag.
    import importlib.util
    spec = importlib.util.spec_from_file_location("texture_usage_compare",
        Path(__file__).resolve().parents[1] / "tools/mac_texture_usage_compare.py")
    usage_comparison = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(usage_comparison)
    result["texture_usage_acceptance"] = usage_comparison.receipt(result)
    (directory / "summary.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n")
    if directory.name.startswith("battle"):
        # Only update an existing generated ledger or the known external archive.
        # A failure to render the index must never lose the per-run evidence.
        script = Path(__file__).resolve().parents[1] / "tools/mac_battle_ledger.py"
        import importlib.util
        spec = importlib.util.spec_from_file_location("mac_battle_ledger", script)
        ledger = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(ledger)
        try:
            ledger.refresh(directory.parent)
        except (OSError, ValueError) as exc:
            print(f"Mac battle summary saved, ledger update failed ({exc})", file=sys.stderr)
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0 if result["run_ok"] else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="operation", required=True)
    live = sub.add_parser("run", help="run an already built Mac play-test")
    for name in ("binary", "rom", "shaders", "pair", "bundle", "run-dir"):
        live.add_argument("--" + name, required=True)
    live.add_argument("--texture-readback", action="store_true",
                      help="use ordinary VideoOut textures and getBytes for a verification control run")
    live.add_argument("--shadow-menu-observe", action="store_true",
                      help="Allow bounded manual observation of the two real post-credits menu controls")
    live.add_argument("--shadow-opening-phase-gate", action="store_true",
                      help="Require the observed fresh title command-stream transition before the first press")
    live.add_argument("--credits-movie", action="store_true",
                      help="dismiss OPENINGCREDITS.BSF before menu input on images containing the full movie")
    live.add_argument("--note", default="", help="describe this change in the local FPS ledger")
    live.add_argument("--encode-thread", type=int, choices=(0, 1),
                      help="override nxnative encoder worker for a same-binary comparison")
    live.add_argument("--sub-merge", type=int, choices=(0, 1),
                      help="override nxnative submission merging for a same-binary comparison")
    live.add_argument("--gpu-every", type=int, default=0,
                      help="diagnostic run with encoder GPU timestamps every N PM4 jobs")
    live.add_argument("--window", action="store_true",
                      help="drive the Mac MTKView and require real drawable presentation times in the battle")
    live.add_argument("--cut-busy", type=int, choices=range(9),
                      help="diagnostic override for nxnative's segment commit limit, 0 permits every cut")
    live.add_argument("--pass-split", type=int, metavar="N",
                      help="diagnostic pass-split threshold: 0 or 64..8192; unset uses the built-in default")
    live.add_argument("--batch-query-post", action="store_true",
                      help="batch consecutive ZPASS CPU post actions without reordering endpoint writes")
    live.add_argument("--optimize-materials", action="store_true",
                      help="prepare newly cached immutable shared material textures for long-lived GPU sampling")
    live.add_argument("--exact-query-spans", action="store_true",
                      help="wait on disjoint physical ZPASS producer ranges instead of their envelope")
    live.add_argument("--ps4-native-feature", choices=PS4_NATIVE_EXPERIMENT, action="append", default=[],
                      help="allowlisted proof/experiment switch; repeat for separate features")
    live.add_argument("--trace-query-spans", action="store_true",
                      help="diagnostic only: identify physical producers and dependency reasons every 60 jobs")
    texture_usage = live.add_mutually_exclusive_group()
    texture_usage.add_argument("--texture-usage", choices=("legacy","exact-color","adaptive"),
                               help="native Mac texture policy; unset uses the linked program default")
    texture_usage.add_argument("--exact-color-views", action="store_const", dest="texture_usage", const="exact-color",
                               help="legacy spelling of --texture-usage exact-color")
    live.add_argument("--trace-texture-usage", action="store_true", help="bounded allocation/view diagnostics, not used for timing")
    live.add_argument("--single-sample", action="store_true",
                      help="use the optional 1x compatibility mode for guest 2x MSAA images on Mac")
    live.add_argument("--shadow-relative-census",action="store_true",
                      help="bounded metadata scout centered at exactly 818 outputs after the controller battle trigger")
    live.add_argument("--capture-missing", action="store_true",
                      help="save registers for the first unhandled shader in the local run directory")
    live.add_argument("--capture-end", action="store_true", help="request one final evidence image")
    live.add_argument("--frame-tolerance", type=int, default=0, help="drift allowed in the reported reference comparison (default: exact)")
    live.add_argument("--timeout", type=float, default=1800)
    offline = sub.add_parser("analyze", help="analyze an existing play-test log without launching it")
    offline.add_argument("--log", required=True)
    args = parser.parse_args(argv)
    if args.operation == "analyze":
        with open(args.log, encoding="utf-8", errors="replace") as f:
            print(json.dumps(summarize(f), ensure_ascii=False, indent=2))
        return 0
    if args.gpu_every < 0:
        parser.error("--gpu-every must be non-negative")
    if args.pass_split is not None and args.pass_split != 0 and not 64 <= args.pass_split <= 8192:
        parser.error("--pass-split must be 0 or between 64 and 8192")
    if args.timeout <= 0 or args.frame_tolerance < 0:
        parser.error("timeout must be positive and frame tolerance non-negative")
    try:
        return run(args)
    except (OSError, ValueError) as error:
        print(f"mac_battle: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())

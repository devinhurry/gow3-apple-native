#!/usr/bin/env python3
"""Repeat the first Mac battle with an existing play-test; never build or launch it on import.

Example (all paths are supplied by the operator):
  python3 tests/mac_battle.py run --binary PLAY_TEST --rom ROM --shaders SHADERS \
      --pair PAIR_PLIST --bundle BUNDLE --run-dir NEW_DIRECTORY
  python3 tests/mac_battle.py analyze --log replay13.log
  python3 tests/mac_battle.py analyze --log play.log --outputs 5581 7020

The pad sequence is transcribed from replay13.log. The first two attack presses
precede the large-DCB anchor used by mirror_actions.py, so they are initially
relative to the acknowledged OPENINGINT skip. If loading finishes earlier,
past presses are recorded as missed and later battle inputs still follow the
large-DCB anchor. Input acknowledgements and frame deviations are recorded.
GNM flip lines are submission notices, not display callbacks; they are only
used to send pad commands and find the anchor.

Host drawn/output rates do not use image differences. Separately, benchmark
mode reports pixel-changing outputs and the cost of comparing them. Neither
metric proves unique game states or physical presentations.
"GPU" and worker waits are separate quantities and must not be added together.
"""

from __future__ import annotations

import argparse
from collections import Counter, deque
import hashlib
import json
import math
import os
import plistlib
from pathlib import Path
import queue
import re
import socket
import statistics
import struct
import subprocess
import sys
import threading
import tempfile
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
FPS_LIMIT = re.compile(r"^Mac Play variable step: fps_limit=(0|24|30|40|48|60|80|120)\s*$")
PSO_STARTUP = re.compile(r"^g3-pso-startup (\d+)/(\d+) failed=(\d+)\s*$")
PRESENTED = re.compile(r"^Mac presentation at (\d+): (\d+\.\d+)(?: picture=(\d+) previous=(\d+) history=(\d+) spatial=([01]))?$")
PIXEL = re.compile(r"^Mac pixel check at (\d+): (\d+) different, (\d+) outputs, ([\d.]+) FPS distinct, ([\d.]+) ms readback per output")
REPLAY = re.compile(r"^Metal 4 replay at (\d+) \(60 outputs\): GPU ([\d.]+) ms, worker wait ([\d.]+) ms, ([\d.]+) passes, ([\d.]+) commits")
GEOMETRY = re.compile(r"^Metal 4 geometry ([\d.]+) draws, [\d.]+ folded clears, waits slot=([\d.]+) result=([\d.]+), missing GPU samples=(\d+)")
WAIT_LINE = re.compile(r"^Metal 4 result waits at (\d+) \(count/ms per output\)(.*)$")
SCANOUT_LINE = re.compile(r"^Metal 4 scanout at (\d+): (.*)$")
SCANOUT_BLOCK = re.compile(r"60 samples, (\d+\.\d+) ms queued, (\d+\.\d+) ms GPU, (\d+\.\d+) ms wakeup, (\d+) independent")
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


def exact_draw_intervals(lines, first, last, raw, *, require_previous=False, blocks=None):
    rows, duplicate = {}, False
    start = first - 1 if require_previous else first
    for line in lines:
        m = EXACT_OUTPUT.fullmatch(line.rstrip())
        if not m:
            continue
        frame, duration, drawn, changed, generated = map(int,m.groups())
        if start <= frame <= last:
            if frame in rows:
                duplicate=True
            rows[frame]=duration,drawn,changed,generated
    if duplicate or rows.keys()!=set(range(start,last+1)) or any(not x[0] or x[3] for x in rows.values()):
        return {"complete": False, "reason": "missing, repeated or malformed per-output records"}
    if require_previous and not rows[start][1]:
        return {"complete": False, "reason": "the preceding output was not a fresh draw"}
    seq=[rows[n] for n in range(first,last+1)]
    if [sum(x[k] for x in seq) for k in range(3)]!=raw:
        return {"complete": False, "reason": "per-output and block records disagree"}
    if blocks is not None:
        for frame, totals in blocks.items():
            block = seq[frame-first-59:frame-first+1]
            if [sum(x[k] for x in block) for k in range(3)] != totals:
                return {"complete": False, "reason": f"per-output records disagree with block ending at {frame}"}
    # Include repetitions between fresh draws. Only the explicit range mode
    # verifies an extra preceding draw outside the measured window.
    draw_times = []
    pending = 0
    seen = require_previous
    for ns,drawn,_,_ in seq:
        pending+=ns
        if drawn:
            if seen:
                draw_times.append(pending)
            pending=0
            seen=True
    order=sorted(draw_times)
    low_count=(len(order)+99)//100
    pct=lambda p: round(order[max(1, math.ceil(p*len(order)))-1]/1e6,3)
    windows=[seq[i:i+60] for i in range(len(seq)-59)]
    return {"complete": bool(order), "new_draw_intervals":len(order),
            "new_draw_p50_ms":pct(.50) if order else None,
            "new_draw_p95_ms":pct(.95) if order else None,
            "new_draw_p99_ms":pct(.99) if order else None,
            "new_draw_low1_count":low_count,
            "new_draw_low1_fps":round(low_count*1e9/sum(order[-low_count:]),3) if low_count else None,
            "longest_new_draw_ms":round(max(order)/1e6,3) if order else None,
            **{f"fraction_above_{hz}fps_budget":round(sum(n*hz>1_000_000_000 for n in order)/len(order),5)
               if order else None for hz in (60,70,90,120)},
            "worst_sliding_60_output_new_draws_per_second":round(min(sum(x[1] for x in w)*1e9/sum(x[0] for x in w) for w in windows),3),
            "note":"new-draw intervals on the existing VideoOut producer, not physical presented frames"}


GPU_WINDOW = re.compile(r"^Metal 4 GPU spans at (\d+)\b")
GPU_SPANS = re.compile(
    r" samples=([1-9]\d*) invalid=0 overflow=0 covered_ms=(\d+\.\d+) gap_ms=(\d+\.\d+)"
    r" max_gap_ms=(\d+\.\d+) after_query_ms=(\d+\.\d+)(?=\s|$)")
GAP_STAGES = ("producer", "recorder", "precommit", "queued", "unknown", "after_present")
GPU_GAPS = re.compile("".join(fr" {name}_ms=(\d+\.\d+)" for name in GAP_STAGES) + r"(?=\s|$)")


def replay_coverage(lines, frames):
    """Use only complete feedback windows aligned with the VideoOut sample.

    Spans are merged within each 60-output window by ReplayTiming.h. Gaps
    describe that queue only. The maximum is already in absolute ms.
    """
    spans = {}
    phases = {}
    for line in lines:
        header = GPU_WINDOW.match(line)
        if not header or (frame := int(header[1])) not in frames:
            continue
        if frame in spans:
            return {"complete": False, "duplicate": frame}
        record = GPU_SPANS.match(line, header.end())
        if not record:
            return {"complete": False, "invalid": frame}
        spans[frame] = (int(record[1]), *map(float, record.groups()[1:]))
        if any(f" {name}_ms=" in line for name in GAP_STAGES):
            fields = GPU_GAPS.match(line, record.end())
            if not fields:
                return {"complete": False, "invalid": frame}
            values = tuple(map(float, fields.groups()))
            gap = spans[frame][2]
            # Five rounded components and one rounded total, in ms. The
            # present and query tags overlap those components.
            if abs(sum(values[:-1]) - gap) > .003001 or values[-1] > gap + .001:
                return {"complete": False, "invalid": frame}
            phases[frame] = values
    missing = sorted(set(frames) - spans.keys())
    if missing or not frames:
        return {"complete": False, "missing": missing}
    samples, covered, gaps, longest, query = zip(*(spans[n] for n in frames))
    result = {"complete": True, "samples": sum(samples),
              "covered_ms_per_output": mean(covered), "gap_ms_per_output": mean(gaps),
              "max_gap_ms": max(longest), "after_query_gap_ms_per_output": mean(query)}
    if phases:
        if phases.keys() != spans.keys():
            return {"complete": False, "missing_phases": sorted(spans.keys() - phases.keys())}
        for name, samples in zip(GAP_STAGES, zip(*phases.values())):
            result[name + "_gap_ms_per_output"] = mean(samples)
    return result


def raw_720_receipt(lines, anchor):
    """Separate exact rendered increments from changed pixels or drawable callbacks."""
    frames = sorted(expected_frames(anchor)) if anchor is not None else []
    # The inclusive battle range already holds twelve full blocks when
    # anchor % 60 is 0 or 1. Otherwise include the final reporting block.
    if len(frames) == 11:
        frames.append(frames[-1] + 60)
    lines = list(lines)
    result = output_receipt(lines, frames)
    result["replay_coverage"] = replay_coverage(lines, frames)
    # Geometry has no frame number of its own. Pair it only with the
    # preceding replay record, including the last block used for FPS.
    draws, seen = {}, set()
    frame = None
    for line in lines:
        if line.startswith("Metal 4 replay at "):
            replay = REPLAY.match(line)
            frame = int(replay[1]) if replay else None
            if frame in frames:
                if frame in seen:
                    return result
                seen.add(frame)
        elif frame in frames and (geometry := GEOMETRY.match(line)):
            if frame in draws or int(geometry[4]):
                return result
            draws[frame] = float(geometry[1])
    if frames and len(draws) == len(frames):
        result["draws_per_output"] = mean(draws.values())
    return result


def output_receipt(lines, frames, *, require_previous=False):
    """Analyze consecutive complete 60-output blocks by their ending frame."""
    lines = list(lines)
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
    if not frames or any(n not in rows for n in frames):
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
    blocks = {n: [rows[n][2], rows[n][0], differences[n][0]] for n in frames}
    precise = exact_draw_intervals(lines, frames[0]-59, frames[-1], [elapsed,fresh,different],
                                   require_previous=require_previous, blocks=blocks)
    return {"complete": not require_previous or precise["complete"],
            "frames": frames, "raw_new_game_draws": fresh, "metal_outputs":60*len(frames),
            "generated":0, "pixel_changes":different, "elapsed_seconds":elapsed/1e9,
            "new_draws_per_second":round(fresh*1e9/elapsed,3),
            "slowest_60_output_new_draws_per_second":round(min(rates),3),
            "pixel_changes_per_second":round(different*1e9/elapsed,3),
            "precise_intervals":precise,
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


def scanout_statistics(lines, expected):
    """Measure the VideoOut copy separately from replay and drawable feedback."""
    records = {}
    for line in lines:
        header = SCANOUT_LINE.match(line)
        if not header or int(header[1]) not in expected:
            continue
        frame = int(header[1])
        block = SCANOUT_BLOCK.fullmatch(header[2])
        # A queue choice is counted even if GPU timestamps are unavailable.
        # Require all 60 timings so the counts and averages cover the same copies.
        if frame in records or not block or int(block[4]) > 60:
            records[frame] = None
        else:
            records[frame] = (float(block[1]), float(block[2]), float(block[3]), int(block[4]))
    valid = [r for r in records.values() if r is not None]
    return {"complete": bool(expected and len(valid) == len(expected)),
            "missing_windows": sorted(expected - records.keys()),
            "invalid_windows": sorted(frame for frame, r in records.items() if r is None),
            "copies": 60 * len(valid),
            "independent_copies": sum(r[3] for r in valid) if valid else None,
            "queued_ms_per_copy": mean(r[0] for r in valid),
            "gpu_ms_per_copy": mean(r[1] for r in valid),
            "wakeup_ms_per_copy": mean(r[2] for r in valid)}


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


def scene_switch_timings(lines, transitions, delay_reset=False):
    """Measure each verified reset by scene and ticket, independently of callback arrival order."""
    migrations, scalers, copies, shown = [], {}, {}, []
    pending_scaler = None
    phases, injected, restarts, modes = {}, {}, {}, {}
    mode = None
    wanted = {row["picture"] for row in transitions}

    def insert(records, key, value):
        if key in records:
            raise ValueError("duplicate scene timing")
        records[key] = value

    for line in lines:
        if line.startswith("framegen source="):
            session = re.match(r"framegen source=(\d+) target=\d+ hz=\d+ mode=(pairs|display) ", line)
            if not session or (int(session[1]) >= 60) != (session[2] == "display"):
                raise ValueError("invalid frame generation session")
            mode = session[2]
        elif line.startswith("[graph-flow] "):
            ticket = int(line.split()[1])
            if ticket in wanted:
                insert(modes, ticket, mode)
        elif line.startswith("[graph-phase] "):
            _, pic, *values = line.split()
            insert(phases, int(pic), list(map(float, values)))
        elif line.startswith("[graph-restart] "):
            _, pic, full = line.split()
            insert(restarts, int(pic), float(full))
        elif line.startswith("[graph-delay-reset] "):
            _, pic, a, b = line.split()
            insert(injected, int(pic), (float(a), float(b)))
        elif line.startswith("[graph-migrate] "):
            fields = line.split()[1:]
            migrations.append((list(map(int, fields[:2])), list(map(float, fields[2:]))))
        elif line.startswith("[graph-scaler] "):
            fields = line.split()[1:]
            if pending_scaler is not None or len(fields) != 10:
                raise ValueError("duplicate or malformed scaler setup")
            pending_scaler = int(fields[0]), list(map(int, fields[1:6])), list(map(float, fields[6:]))
        elif line.startswith("[graph-copy] "):
            fields = line.split()[1:]
            insert(copies, int(fields[0]), list(map(float, fields[1:])))
        elif line.startswith("[graph-source] "):
            _, picture, _, scene, _, reset, _, _ = map(int, line.split()[1:])
            # VideoOut can publish the same scene frame again after a raw
            # picture. Match each setup to its own following publication.
            if pending_scaler is not None:
                frame, dims, times = pending_scaler
                if frame != scene or reset != 1:
                    raise ValueError("scaler does not match reset publication")
                insert(scalers, picture, (dims, times))
                pending_scaler = None
        elif line.startswith("Mac presentation at "):
            match = PRESENTED.fullmatch(line.strip())
            if match and match[3] and float(match[2]) > 0:
                shown.append((float(match[2]), int(match[3]), int(match[4])))
    if pending_scaler is not None or not scalers.keys() <= copies.keys():
        raise ValueError("unmatched scaler setup")
    if len(migrations) != 2 or len(wanted) != 2 or len(transitions) != 2:
        raise ValueError("missing scene switch timings")
    if set(injected) != (wanted if delay_reset else set()):
        raise ValueError("missing or unexpected reset delay")
    shown.sort()
    result = []
    for change, (source, migration) in zip(transitions, migrations):
        pic = change["picture"]
        dims, scaler = scalers.get(pic, (None, []))
        copy = copies.get(pic, [])
        index = next((i for i, (_, p, prev) in enumerate(shown) if p == pic and not prev), None)
        if (source != change["source"] or dims != source + change["target"] + [1] or index is None
                or (len(migration), len(scaler), len(copy)) != (5, 4, 3)):
            raise ValueError("missing or mismatched scene timing")
        present = shown[index][0]
        times = migration + scaler + copy + [present]
        if any(not math.isfinite(t) or t <= 0 for t in times) or times != sorted(times):
            raise ValueError("invalid scene timing order")
        queued, start, wait, drained, migrated = migration
        setup, detached, scaled, ready = scaler
        encoded, feedback, published = copy
        # Count all intervals ending during preparation, including the one
        # that straddles the request. A short final gap can hide earlier stalls.
        def intervals(originals_only):
            stamps = [t for t, _, prev in shown[:index+1] if not originals_only or not prev]
            if stamps[0] >= queued:
                raise ValueError("missing pre-switch presentation")
            return [1000*(right-left) for left, right in zip(stamps, stamps[1:]) if right >= queued]

        # A guest hold can change the active source rate. Use the session
        # that processed this reset, not the requested FPS cap.
        if not modes.get(pic):
            raise ValueError("missing reset session")
        timing = dict(mode=modes[pic])
        if modes[pic] == "display":
            if delay_reset or change["reseeded"] or pic in phases or pic in restarts:
                raise ValueError("paired schedule on display link")
        else:
            if len(phases.get(pic, [])) != 5:
                raise ValueError("missing reset schedule")
            now, old, scheduled, refresh, interval = phases[pic]
            if (not all(math.isfinite(t) and t > 0 for t in phases[pic])
                    or not feedback <= now <= present or scheduled > present
                    or (change["reseeded"] and not old <= now < scheduled)):
                raise ValueError("invalid reset schedule")
            full = restarts.get(pic)
            if (change["reseeded"] != (full is not None)
                    or (full is not None and (not math.isfinite(full) or full < scheduled))):
                raise ValueError("invalid full-interval target")
            delay = 0
            if delay_reset:
                a, b = injected[pic]
                if not feedback <= a < b <= published or b-a < .1499 or not change["reseeded"]:
                    raise ValueError("reset delay did not exercise a missed deadline")
                delay = b-a
            timing.update(injected_ms=1000*delay, deadline_lead_ms=1000*(scheduled-now),
                          target_advance_ms=1000*(full-scheduled) if full is not None else None,
                          decision_to_present_ms=1000*(present-now), refresh_ms=1000*refresh,
                          input_interval_ms=1000*interval)
        displayed = intervals(False)
        originals = intervals(True)
        result.append(dict(picture=pic, prepare_to_migration_ms=1000*(start-queued),
                           **timing,
                           peak_present_gap_ms=max(displayed), peak_original_gap_ms=max(originals),
                           intervening_originals=len(originals)-1,
                           prepare_to_present_ms=1000*(present-queued),
                           migration_ms=1000*(migrated-start), drain_ms=1000*(drained-wait),
                           detach_ms=1000*(detached-setup), replace_scaler_ms=1000*(scaled-detached),
                           create_resources_ms=1000*(ready-scaled), encode_feedback_ms=1000*(feedback-encoded),
                           feedback_to_publish_ms=1000*(published-feedback), publish_to_present_ms=1000*(present-published),
                           prior_present_gap_ms=displayed[-1]))
    return result


def link_clock_receipt(plans, flows, callbacks, first, last):
    """Check the native equal-rate clock against actual submitted and shown tickets."""
    if not plans:
        return None
    refresh = 1/60
    originals, midpoints = {}, {}
    window, sampled_midpoints = set(), set()
    for output, t, pic, prev, _, _ in callbacks:
        if pic not in plans or t <= 0:
            continue
        stamps = midpoints if prev else originals
        if pic in stamps or t < plans[pic][0]:
            raise ValueError("duplicate or premature display link ticket")
        stamps[pic] = t
        if first <= output <= last:
            (sampled_midpoints if prev else window).add(pic)
    for pic in sampled_midpoints | (midpoints.keys() & window):
        if not originals.get(pic-1, math.inf) < midpoints[pic] < originals.get(pic, 0):
            raise ValueError("unbracketed display link midpoint")
    encoded, shown, latencies = 0, 0, []
    for pic, (published, target, lead, prior, due, held, generate) in plans.items():
        if (pic not in flows or not all(math.isfinite(t) and t >= 0 for t in (published, target, lead, prior, due))
                or not published or held not in (0, 1) or generate not in (0, 1)
                or bool(flows[pic][0]) != bool(generate)):
            raise ValueError("invalid display link flow plan")
        if target:
            if (not 0 < lead <= 4.25*refresh+1e-8 or abs(due-published-lead) > refresh/2+1e-8
                    or abs((due-target)/refresh-round((due-target)/refresh)) > 1e-6):
                raise ValueError("invalid display link phase")
        elif lead or due or generate:
            raise ValueError("display link plan without a clock")
        if generate:
            if (pic-1 not in plans or not 0 < published-plans[pic-1][0] <= 1/15+1e-8
                    or due-prior <= 1.5*refresh or due-target < (2-held)*refresh-1e-8
                    or due-plans[pic-1][0]-lead < 1.5*refresh-1e-8):
                raise ValueError("display link midpoint has no free refresh")
        if pic in window:
            if pic in midpoints:
                if not generate:
                    raise ValueError("unplanned display link midpoint")
                shown += 1
            encoded += int(generate)
            latencies.append(1000*(originals[pic]-published))
    latencies.sort()
    return dict(plans=len(plans), originals=len(window), encoded=encoded, shown=shown,
                publish_to_present_median_ms=statistics.median(latencies) if latencies else None,
                publish_to_present_p95_ms=latencies[math.ceil(.95*len(latencies))-1] if latencies else None)


def display_graph_receipt(lines, expected, upscale, generate, switch=None, defer=None, defer_count=1, publication=False, stall=None, pressure=None):
    """Join confirmed drawable inputs to completed ring copies and observed guest flips."""
    if not expected:
        raise ValueError("empty display graph window")
    first, last = min(expected)-59, max(expected)
    sources, flips, matches, callbacks = {}, {}, Counter(), []
    resets, flows, requests, migrations = {}, {}, [], []
    registrations, reseeded, busy = set(), set(), set()
    recovered, deferred, missed, inputs = {}, [], {}, {}
    stalls = []
    pending_slots, resumed, released = {}, {}, []
    plans, link_originals = {}, {}
    same_rate = False
    for line in lines:
        if line.startswith("framegen source="):
            same_rate = line.startswith("framegen source=60 target=60 hz=60 mode=display ")
        elif line.startswith("[graph-link-original] "):
            _, pic, published = line.split()
            pic, published = int(pic), float(published)
            if not same_rate or pic in link_originals or not 0 < published < math.inf:
                raise ValueError("invalid original-only link input")
            link_originals[pic] = published
        elif line.startswith("[graph-link] "):
            _, pic, *times, held, generated = line.split()
            pic = int(pic)
            if len(times) != 5 or pic in plans or not same_rate:
                raise ValueError("invalid display link clock record")
            plans[pic] = (*map(float, times), int(held), int(generated))
        elif line.startswith("[graph-source] "):
            flip, picture, slot, scene, depth, reset, spatial, path = map(int, line.split()[1:])
            if (flip != len(sources)+1 or picture <= 0 or picture in sources or scene < 0 or
                    any(x not in (0, 1) for x in (depth, reset, spatial)) or
                    path not in (0, 1, 2) or (path and not depth) or
                    (not scene and (depth or reset or spatial))):
                raise ValueError("invalid or repeated ring publication")
            if scene and not reset:
                prior = sources.get(picture-1)
                if not prior or prior[2] != scene-1 or not prior[2] or depth != prior[3]:
                    raise ValueError("temporal history crossed a discontinuity")
            sources[picture] = (flip, slot, scene, depth, reset, spatial, path)
        elif line.startswith("[graph-reset] "):
            picture, iw, ih, ow, oh = map(int, line.split()[1:])
            if picture in resets or min(iw, ih, ow, oh) <= 0:
                raise ValueError("invalid MetalFX reset dimensions")
            resets[picture] = ((iw, ih), (ow, oh))
        elif line.startswith("[graph-flow] "):
            picture, previous, history, reset = map(int, line.split()[1:])
            if not generate or picture in flows or reset not in (0, 1) or (reset and previous):
                raise ValueError("invalid frame generation operation")
            if same_rate != (picture in plans):
                raise ValueError("missing or unexpected display link clock")
            flows[picture] = (previous, history, reset)
        elif line.startswith("[graph-input] "):
            _, pic, reset, published, start, end = line.split()
            pic, reset = int(pic), int(reset)
            published, start, end = map(float, (published, start, end))
            if (not generate or pic <= 0 or pic in inputs or reset not in (0, 1)
                    or not 0 < published < math.inf or not 0 < start <= end < math.inf):
                raise ValueError("invalid publication capture")
            if pressure and pressure[0] <= pic < pressure[0]+pressure[1] and not released:
                raise ValueError("slot reused before release")
            if inputs:
                prev = next(reversed(inputs))
                if pic <= prev or published <= inputs[prev][1] or start < inputs[prev][3]:
                    raise ValueError("out-of-order publication capture")
            inputs[pic] = (reset, published, start, end)
        elif line.startswith("[graph-pending] "):
            _, pic, depth, timestamp = line.split()
            pic, depth, timestamp = int(pic), int(depth), float(timestamp)
            if (not generate or pic in pending_slots or pic in inputs or depth not in (1, 2)
                    or not 0 < timestamp < math.inf):
                raise ValueError("invalid pending publication")
            pending_slots[pic] = (depth, timestamp)
        elif line.startswith("[graph-resume] "):
            pic, current, retry = map(int, line.split()[1:])
            if pic in resumed or pic not in pending_slots or pic not in inputs:
                raise ValueError("duplicate or premature slot recovery")
            resumed[pic] = (current, retry)
        elif line.startswith("[graph-release-slots] "):
            last_held, count, slots = map(int, line.split()[1:])
            if last_held not in pending_slots:
                raise ValueError("premature slot release")
            released.append((last_held, count, slots))
        elif line.startswith("[graph-stall] "):
            _, left, right, a, b = line.split()
            stalls.append((int(left), int(right), float(a), float(b)))
        elif line.startswith("[graph-defer] "):
            deferred.append(int(line.split(maxsplit=1)[1]))
        elif line.startswith("[graph-recover] "):
            _, prior, prev, latest, reset, a, b = line.split()
            prior, prev, latest, reset = map(int, (prior, prev, latest, reset))
            if (not generate or not 0 < prior < prev or latest != prev+1 or prev in recovered or
                    not 0 < float(a) < float(b) < math.inf):
                raise ValueError("invalid capture recovery")
            recovered[prev] = (prior, latest, reset)
        elif line.startswith("[graph-gap] "):
            prior, latest, compatible, free = map(int, line.split()[1:])
            if (not generate or not 0 < prior < latest-1 or latest-1 in missed or compatible not in (0, 1)
                    or not 0 <= free <= 3 or (compatible and free >= 2)):
                raise ValueError("invalid capture gap")
            missed[latest-1] = (prior, latest)
        elif line.startswith("[graph-busy] "):
            picture = int(line.split(maxsplit=1)[1])
            if not generate or picture in busy:
                raise ValueError("invalid occupied frame generation slot report")
            busy.add(picture)
        elif line.startswith("[graph-reseed] "):
            picture = int(line.split(maxsplit=1)[1])
            if picture in reseeded:
                raise ValueError("repeated frame generation clock reset")
            reseeded.add(picture)
        elif switch and line.startswith("iOS VideoOut: ") and " render targets " in line:
            m = re.match(r"iOS VideoOut: [1-9]\d* render targets (\d+)x(\d+),", line)
            if not m or min(map(int, m.groups())) <= 0:
                raise ValueError("invalid VideoOut registration")
            registrations.add(tuple(map(int, m.groups())))
        elif switch and line.startswith("Play scene-size="):
            m = re.fullmatch(r"Play scene-size=(\d+)p limit=(\d+)x(\d+) dynamic=0", line.strip())
            if not m:
                raise ValueError("unexpected live scene request")
            requests.append(tuple(map(int, m.groups())))
        elif switch and line.startswith("Metal 4 scene "):
            m = re.fullmatch(r"Metal 4 scene (\d+)x(\d+) logical (\d+)x(\d+) migrated=(\d+)", line.strip())
            if not m:
                raise ValueError("unexpected scene migration")
            migrations.append(tuple(map(int, m.groups())))
        elif line.startswith("[graph-flip] "):
            flip, job, slot, write = map(int, line.split()[1:])
            if flip in flips:
                raise ValueError("duplicate guest flip")
            flips[flip] = (job, slot, write)
        elif line.startswith("VideoOut guest-eop "):
            fields = dict(pair.split("=") for pair in line.split()[2:])
            if fields["directMatch"] == "1" and fields["slot"] == fields["writerSlot"]:
                matches[int(fields["job"]), int(fields["slot"]), int(fields["write"])] += 1
        elif line.startswith("Mac presentation at "):
            m = PRESENTED.fullmatch(line.strip())
            if not m or m[3] is None or not math.isfinite(float(m[2])):
                raise ValueError("missing drawable input tickets")
            callbacks.append((int(m[1]), float(m[2]), int(m[3]), int(m[4]), int(m[5]), int(m[6])))
    if len(sources) < last or len(flips) != len(sources):
        raise ValueError("incomplete display graph")
    direct = set()
    for picture, (flip, slot, *_) in sources.items():
        if flip not in flips or flips[flip][1] != slot:
            raise ValueError("ring publication does not match guest flip")
        job, _, write = flips[flip]
        if job and write and matches[flips[flip]] == 1:
            direct.add(picture)
    if resets.keys() != {pic for pic, source in sources.items() if source[4]}:
        raise ValueError("missing or unmatched MetalFX reset")

    # Check every encoded pair, including skipped drawables and the opening.
    # On the first pair after reset the older input must be the new seed.
    for picture, (previous, history, reset) in flows.items():
        if picture not in sources or ((picture in resets or picture-1 not in flows) and not reset):
            raise ValueError("flow ignored temporal reset or capture gap")
        if not previous:
            if history:
                raise ValueError("history without interpolation")
            continue
        if (previous+1 != picture or history not in (previous, previous-1) or
                previous not in flows or history not in flows or
                (history != previous and flows[previous][2]) or
                len({bool(sources[p][2]) for p in (picture, previous, history)}) != 1):
            raise ValueError("invalid interpolation history")

    for pic, (reset, *_) in inputs.items():
        if (pic not in sources or reset != sources[pic][4] or pic in busy or pic in missed
                or pic in recovered or pic-1 in recovered):
            raise ValueError("publication capture contradicts ring input")
    if deferred != ([] if defer is None else list(range(defer, defer+defer_count))):
        raise ValueError("missing or unexpected deferred notification")
    for pic, (prior, latest, reset) in recovered.items():
        if (not {prior, pic, latest} <= sources.keys() or pic in missed or pic in busy or latest in busy
                or reset != sources[pic][4] or sources[pic][5] != sources[latest][5]):
            raise ValueError("recovery contradicts publication")
    for pic, (prior, latest) in missed.items():
        if not {prior, pic, latest} <= sources.keys() or pic in flows:
            raise ValueError("capture gap contradicts publication")
    if any(pic not in sources or pic in flows for pic in busy):
        raise ValueError("occupied slots contradict flow capture")
    if any(pic not in resets or flows.get(pic) != (0, 0, 1) for pic in reseeded):
        raise ValueError("clock restarted outside an encoded temporal reset")
    originals, pairs, shown = set(), set(), []
    counts = Counter()
    for output, when, picture, previous, history, spatial in callbacks:
        if picture not in sources or when < 0 or (not previous and history):
            raise ValueError("invalid generated or original drawable inputs")
        if previous and flows.get(picture) != (previous, history, 0):
            raise ValueError("drawable does not match encoded flow")
        if sources[picture][2] and spatial != sources[picture][5]:
            raise ValueError("spatial pass does not match temporal output")
        if not first <= output <= last:
            continue
        counts["callbacks"] += 1
        if not when:
            continue
        counts["spatial"] += spatial
        shown.append(when)
        if previous:
            if (previous, picture) in pairs:
                raise ValueError("duplicate interpolated presentation")
            pairs.add((previous, picture))
            counts["direct_pairs"] += previous in direct and picture in direct
            counts["direct_history"] += previous in direct and picture in direct and history in direct
            counts["older"] += history != previous
        else:
            originals.add(picture)
            counts["direct_originals"] += picture in direct
            _, _, scene, depth, reset, spatial, path = sources[picture]
            counts["temporal"] += bool(scene)
            counts["depth"] += depth
            counts["history"] += bool(scene and not reset)
            counts["hybrid"] += spatial
            counts["depth_bound"] += path != 0
            counts["color_bound"] += path == 2
    if (not originals or (generate and not pairs) or counts["direct_originals"] != len(shown)-len(pairs)
            or counts["direct_history"] != len(pairs)):
        raise ValueError("missing confirmed drawable or unmatched guest input")
    if upscale == "spatial" and (counts["temporal"] or not counts["spatial"]):
        raise ValueError("missing spatial pass or unexpected temporal history")
    if upscale != "spatial" and not (counts["history"] and counts["depth"]):
        raise ValueError("missing temporal history or depth")
    if (upscale == "hybrid") != bool(counts["hybrid"]):
        raise ValueError("hybrid second stage did not match the requested run")
    # Never infer display coverage from a matching count: the callback
    # clock can lag the source and repeat or omit individual originals.
    begin, end = min(originals), max(originals)
    published = {n for n in sources if begin <= n <= end}
    if len(published) != end - begin + 1:
        raise ValueError("missing ring publication between confirmed originals")
    gaps = published - originals

    # A callback can arrive out of order. Compare its actual presentation
    # timestamp, and reject repeated submissions of either original.
    def presentation_time(picture, previous, reason="deferred"):
        stamps = [t for _, t, p, prev, _, _ in callbacks if (p, prev) == (picture, previous)]
        if len(stamps) != 1 or stamps[0] <= 0:
            raise ValueError(f"missing or duplicate {reason} presentation")
        return stamps[0]
    if defer is not None:
        # Require the entire suppressed range plus the first following input.
        # Paired sessions admit every source at publication. A display-link
        # session can recover only its single preceding notification.
        required = set(deferred) | {defer+defer_count}
        if (not deferred or not required <= originals or not required <= flows.keys()
                or (publication and not required <= inputs.keys())
                or (not publication and (defer_count != 1 or defer not in recovered
                                         or recovered[defer][:2] != (defer-1, defer+1)))
                or any(flows[p][2] != sources[p][4] or (not flows[p][2] and flows[p][0] != p-1)
                       for p in required)):
            raise ValueError("deferred picture was not captured and displayed with correct history")
        left = presentation_time(defer, 0)
        for pic in deferred:
            right = presentation_time(pic+1, 0)
            if left >= right or ((pic, pic+1) in pairs and not left < presentation_time(pic+1, pic) < right):
                raise ValueError("out-of-order deferred presentation")
            left = right
    transitions = []
    if switch:
        initial, other = switch
        if (len(registrations) != 1 or [r[0] for r in requests] != [other, initial] or len(migrations) != 2 or
                any(r[1:] != m[:2] or m[2:4] not in registrations or m[4] <= 0
                    for r, m in zip(requests, migrations))):
            raise ValueError("missing requested scene migrations")
        # Picture ordinals and callback arrival ordinals are separate clocks.
        changed = []
        for pic, dims in sorted(resets.items()):
            if pic > end:
                break
            if pic <= begin:
                changed = [(pic, dims)]
            elif not changed or dims != changed[-1][1]:
                changed.append((pic, dims))
        if (len(changed) != 3 or [d[0] for _, d in changed] != [requests[1][1:], requests[0][1:], requests[1][1:]]
                or len({d[1] for _, d in changed}) != 1):
            raise ValueError("expected two input switches at fixed MetalFX output size")
        for pic, (src, dst) in changed[1:]:
            if (pic not in originals or flows.get(pic) != (0, 0, 1) or
                    flows.get(pic+1) != (pic, pic, 0) or (pic, pic+1) not in pairs or
                    not any(b < pic for _, b in pairs)):
                raise ValueError("unverified reset or post-switch interpolation")
            if (pic+1 not in originals or
                    not presentation_time(pic, 0, "reset") < presentation_time(pic+1, pic, "reset")
                    < presentation_time(pic+1, 0, "reset")):
                raise ValueError("out-of-order post-switch presentation")
            transitions.append(dict(picture=pic, source=list(src), target=list(dst),
                                    logical=list(next(iter(registrations))), reseeded=pic in reseeded))
    if link_originals.keys() & flows.keys() or not link_originals.keys() <= sources.keys():
        raise ValueError("original-only link ticket contradicts capture")
    for p, timestamp in link_originals.items():
        if p in inputs and timestamp != inputs[p][1]:
            raise ValueError("original-only link publication time mismatch")
    if plans and inputs:
        publication = True
        for p in plans.keys() & inputs.keys():
            if plans[p][0] != inputs[p][1]:
                raise ValueError("link publication time mismatch")
        if (originals & inputs.keys()) - flows.keys() - link_originals.keys():
            raise ValueError("unaccounted display link capture")
    if len(released) != int(pressure is not None):
        raise ValueError("missing or unexpected slot release")
    if not pending_slots.keys() <= sources.keys() or not resumed.keys() <= pending_slots.keys():
        raise ValueError("unmatched pending publication")
    for pic, (current, retry) in resumed.items():
        if (not pic <= current <= pic+1 or current not in sources or retry not in (0, 1)
                or pic not in inputs or inputs[pic][1] != pending_slots[pic][1]
                or inputs[pic][2] < inputs[pic][1] or (not retry and pic == current)):
            raise ValueError("invalid resumed publication")
    if pending_slots.keys() & inputs.keys() != resumed.keys():
        raise ValueError("missing resumed publication")
    slot_receipt = None
    if pressure:
        start, count = pressure
        last_held = start + count - 1
        protected = range(start-3, start)
        blocked = range(start, last_held+1)
        kept = range(max(start, last_held-1), last_held+1)
        evicted = set(blocked) - set(kept)
        if (not publication or released != [(last_held, count, 3)] or not 1 <= count <= 3
                or not set(protected) <= originals & inputs.keys()
                or any(p not in pending_slots or pending_slots[p][0] != min(p-start+1, 2) for p in blocked)
                or any(pending_slots[p][1] <= pending_slots[p-1][1] for p in blocked if p > start)
                or busy.intersection(blocked) != evicted or not evicted <= gaps
                or evicted.intersection(inputs.keys() | flows.keys() | resumed.keys())
                or any(resumed.get(p) != (last_held, 1) or inputs[p][2] < pending_slots[last_held][1]
                       for p in kept)):
            raise ValueError("unverified slot saturation or recovery")
        required = [*protected, *kept, last_held+1]
        if not set(required) <= originals & (flows.keys() | link_originals.keys()) & inputs.keys():
            raise ValueError("missing original after slot pressure")
        left = presentation_time(required[0], 0, "slot")
        if left < inputs[required[0]][2]:
            raise ValueError("premature slot presentation")
        for prev, p in zip(required, required[1:]):
            right = presentation_time(p, 0, "slot")
            if (not left < right or right < inputs[p][2] or
                    ((prev, p) in pairs and not left < presentation_time(p, prev, "slot") < right)):
                raise ValueError("out-of-order slot recovery")
            left = right
        if evicted and kept.start in flows and flows[kept.start] != (0, 0, 1):
            raise ValueError("missing history reset after slot eviction")
        slot_receipt = dict(first=start, count=count, resumed=list(kept), evicted=sorted(evicted),
                            publish_to_capture_ms=[1000*(inputs[p][2]-inputs[p][1]) for p in kept],
                            publish_to_present_ms=[1000*(presentation_time(p, 0, "slot")-inputs[p][1]) for p in kept])
    if len(stalls) != int(stall is not None):
        raise ValueError("missing or unexpected main-thread stall")
    stall_receipt = None
    if stall:
        left, right, a, b = stalls[0]
        if (not publication or left != stall[0] or not 0 < a < b < math.inf or
                (b-a)*1000 < stall[1]-.1 or right-left < 3 or right-left > len(sources)):
            raise ValueError("invalid main-thread stall")
        pending = set(range(left+1, right+1))
        if (not pending <= inputs.keys() or not pending <= originals or not pending <= flows.keys()
                or any(not a <= inputs[p][2] <= inputs[p][3] <= b for p in pending)):
            raise ValueError("missing publication, flow or original during stall")
        # Use the drawable's actual presentation time. The notification itself
        # may be delivered only after the main run loop resumes.
        confirmed = {}
        for _, t, p, prev, _, _ in callbacks:
            if p in pending and not prev:
                if p in confirmed or t < inputs[p][2]:
                    raise ValueError("duplicate or premature stalled original")
                confirmed[p] = t
        if any(confirmed[p] <= confirmed[p-1] for p in range(left+2, right+1)):
            raise ValueError("out-of-order stalled originals")
        real = {p for p, t in confirmed.items() if a <= t <= b}
        generated = set()
        for _, t, p, prev, _, _ in callbacks:
            if prev in real and p in real:
                if not confirmed[prev] < t < confirmed[p] or p in generated:
                    raise ValueError("invalid stalled interpolation time")
                generated.add(p)
        if len(real) < 2 or not generated:
            raise ValueError("no confirmed paired presentation during main-thread stall")
        stall_receipt = dict(start_picture=left, end_picture=right, duration_ms=1000*(b-a),
                             captured=len(pending), originals_during=len(real), pairs_during=len(generated))
    if publication and not originals.intersection(inputs):
        raise ValueError("no displayed originals captured at publication")
    # The timer brackets CPU encoding and commit only. It excludes GPU
    # execution, worker scheduling and any subsequent drawable waits.
    durations = sorted((end-start)*1e6 for _, _, start, end in inputs.values())
    capture_us = None
    if durations:
        capture_us = dict(median=round(statistics.median(durations), 3),
                          p95=round(durations[math.ceil(len(durations)*.95)-1], 3),
                          maximum=round(durations[-1], 3))
    clock = link_clock_receipt(plans, flows, callbacks, first, last)
    return dict(link_clock=clock, upscale=upscale, frame_generation=generate, first=first, last=last, transitions=transitions,
                link_originals=len(link_originals), link_direct_inputs=len(link_originals.keys() & inputs.keys()),
                slot_pressure=slot_receipt, all_pending=len(pending_slots), all_resumed=len(resumed),
                main_stall=stall_receipt, publication_capture_us=capture_us, publication_without_flow=len(inputs.keys()-flows.keys()),
                callbacks=counts["callbacks"], unconfirmed=counts["callbacks"]-len(shown),
                all_resets=len(resets), all_flows=len(flows), all_flow_resets=sum(v[2] for v in flows.values()),
                all_shared_resets=len(resets.keys() & flows.keys()), all_reseeded=len(reseeded),
                all_encoded_pairs=sum(bool(v[0]) for v in flows.values()),
                original_first=begin, original_last=end, original_gaps=len(gaps),
                deferred_picture=defer, deferred_count=len(deferred), publication_inputs=len(inputs),
                publication_originals=len(originals & inputs.keys()), publication_gaps=len(gaps & inputs.keys()),
                recovered=sorted(recovered), recovery_misses=sorted(missed),
                recovered_originals=len(originals & recovered.keys()),
                gaps_with_flow=len(gaps & flows.keys()), gaps_busy=len(gaps & busy), all_busy=len(busy),
                originals=len(shown)-len(pairs), distinct_originals=len(originals),
                generated=len(pairs), direct_originals=counts["direct_originals"],
                direct_pairs=counts["direct_pairs"], temporal=counts["temporal"], depth=counts["depth"],
                direct_history=counts["direct_history"], older=counts["older"], spatial=counts["spatial"],
                continued_history=counts["history"], hybrid=counts["hybrid"],
                depth_bound=counts["depth_bound"], color_bound=counts["color_bound"],
                published_depth_bound=sum(s[6] != 0 for s in sources.values()),
                published_color_bound=sum(s[6] == 2 for s in sources.values()))


def render_pass_costs(lines, jobs, window):
    """Rank whole passes by cumulative time per sampled job, including jobs without a hit."""
    marker = re.compile(r"^\[gnm-program\] F(\d+) (\d+) (\S+) ([0-9a-f]{16}) ")
    labels = {}
    for line in lines:
        if match := marker.match(line):
            key = int(match[1]), int(match[2])
            if key[0] in window:
                labels[key] = (match[3], match[4]) if key not in labels else None

    sampled = window.intersection(jobs)
    if not sampled:
        return None
    by_program, by_target = {}, {}
    unmatched = ambiguous = 0
    for job in sorted(sampled):
        # A missing counter can leave a hole. Never assign an encoder's
        # label to the following timestamp, or count an ambiguous slot twice.
        counts = Counter(enc.idx for enc in jobs[job])
        for enc in jobs[job]:
            if enc.kind != "R":
                continue
            if counts[enc.idx] != 1:
                ambiguous += 1
                continue
            target = (enc.w, enc.h, enc.colors, enc.cfmt if enc.colors else 0,
                      enc.dfmt if enc.depth else 0)
            by_target.setdefault(target, []).append(enc)
            label = labels.get((job, enc.idx))
            if not label:
                unmatched += 1
                continue
            by_program.setdefault((*target, *label), []).append(enc)

    def rank(groups):
        rows = []
        for (width, height, colors, color, depth, *label), passes in groups.items():
            row = dict(width=width, height=height, colors=colors, color_format=color,
                       depth_format=depth, passes=len(passes),
                       jobs_with_pass=len({p.frame for p in passes}),
                       draws_per_job=round(sum(p.draws for p in passes)/len(sampled), 3),
                       us_per_job=round(sum(p.us for p in passes)/len(sampled), 3))
            if label:
                row.update(marker=label[0], program=label[1])
            rows.append(row)
        return sorted(rows, key=lambda row: -row["us_per_job"])

    return {"sampled_jobs": len(sampled), "unmatched_render_passes": unmatched,
            "excluded_ambiguous_render_records": ambiguous,
            "by_target": rank(by_target), "by_program": rank(by_program),
            "note": "First-PS labels identify whole passes, which may use multiple programs. "
                    "Relaxed timestamp ranges may overlap."}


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

    return {"after_initial_depth": pack(after_depth), "later_boundaries": pack(later),
            "render_pass_costs": render_pass_costs(lines, jobs, window)}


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
    # Progress reports are cumulative. Keep the last observation even when
    # startup stopped before the game reached the battle.
    warmup = None
    for line in reversed(lines):
        if match := PSO_STARTUP.match(line):
            done, total, failed = map(int, match.groups())
            warmup = dict(done=done, total=total, failed=failed)
            break
    if anchor is None:
        anchor = anchor_from_lines(lines)
    if anchor is None:
        return {"anchor": None, "failures": ["battle anchor not observed"], "valid_window": False,
                "pso_startup": warmup}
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
    fps_limit = next((int(m[1]) for line in lines if (m := FPS_LIMIT.match(line))), None)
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
    return {"anchor": anchor, "pass_split_policy": policy, "fps_limit": fps_limit,
            "pso_startup": warmup,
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
            "scanout": scanout_statistics(lines, expected),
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


# One native-endian local datagram. The child polls it from the output
# callback without touching storage. See BenchPad.h.
PAD_PACKET = struct.Struct("=6I")


def write_pad(channel, buttons, hold, x, y):
    packet = PAD_PACKET.pack(int(buttons, 16), hold, x, y, 128, 128)
    if channel.send(packet) != len(packet):
        raise OSError("incomplete benchmark pad message")


class Controller:
    def __init__(self, channel, tolerance=0, *, credits_movie=False):
        self.credits_movie = credits_movie
        self.credits_skipped = False
        self.channel, self.tolerance = channel, tolerance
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
        m = SUBMIT.search(line)
        if m and self.anchor is None and self.frame >= 1900 and int(m.group(1)) >= 1_000_000:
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
        action = self.action()
        if action and not self.pending and self.frame >= action[0] - 1:
            target, (buttons, hold, x, y), phase = action
            write_pad(self.channel, buttons, hold, x, y)
            self.pending = action


def check_benchmark_binary(binary):
    required = {b"G3_BENCH_NO_AUTO_CAPTURE", b"G3_BENCH_PAD_SOCKET"}
    with open(binary, "rb") as f:
        tail = b""
        while chunk := f.read(1024 * 1024):
            data = tail + chunk
            required = {key for key in required if key not in data}
            if not required:
                return
            tail = data[-64:]
    missing = ", ".join(sorted(key.decode() for key in required))
    raise ValueError(f"rebuild play-test for the battle benchmark, missing {missing}")


def benchmark_environment(user, directory, *, fps_limit=None):
    # In particular, inherited pad replay/record or shader capture settings
    # would add input or write artifacts outside the requested directory.
    prefixes = ("G3_", "GOW3_", "PS4_GNM_", "DM_", "DYLD_")
    env = {key: value for key, value in os.environ.items() if not key.startswith(prefixes)}
    env.update(G3_GNM_TRACE="1", G3_METAL_STATS="1", G3_CAPTURE_INTERVAL="0",
               G3_BENCH_NO_AUTO_CAPTURE="1", GOW3_GPU_USER_DIR=str(user), TMPDIR=str(directory))
    if fps_limit is not None:
        env["G3_MAC_FPS_LIMIT"] = str(fps_limit)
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


class FixedController(Controller):
    """Wait for the full movie menu and its first loaded combat prelude."""
    ready = None
    intro_stream = False

    def action(self):
        if self.stage == 3 and not self.opening and self.frame >= self.previous + 210:
            self.stage = 2
        if self.stage == 2:
            return self.previous + 180, ["2000", 6, 128, 128], "intro"
        if self.stage == 4 and not self.anchor and self.pre < len(PRELUDE):
            if self.ready is None:
                return None
            target, command, phase = super().action()
            return max(target, self.ready + 3 + self.pre * 10), command, phase
        return super().action()

    def feed(self, line):
        if self.stage == 4 and not self.anchor and self.frame > self.skip + 12000:
            self.error = "first battle DCB did not follow opening skip"
            return
        if self.stage == 4 and not self.anchor and self.ready is None:
            # The original prelude moves from 22 to 23 host passes, but
            # direct depth removes one from both. Anchor to the two guest
            # seven-DCB sequences instead. The alternating buffer sizes
            # precede the first battle by the same interval on either path.
            if re.match(r"^GNM submit \d+ dcb=7 bytes=(31688|31824)\b", line):
                self.intro_stream = True
            elif self.intro_stream and re.match(r"^GNM submit \d+ dcb=7 bytes=(40244|40380)\b", line):
                self.ready = self.frame + 85
        super().feed(line)


# Exact byte counts for the untimed plane comparisons. The two particle
# controls check the same colors and D32. Only the depth join includes S8.
FIXED_POST_BYTES = {
    "grade": 1280*720*4,
    "output": 1280*720*4,
    "exposure": 73*4,
    "fills": 640*360*8,
    "particles": 640*360*12,
    "particle-depth": 640*360*13,
}


def clear_failure(lines):
    """Recover repeat diagnostics only. This is never a successful replay receipt."""
    result = {}
    for line in lines:
        if not line.startswith("fixed clear failure "):
            continue
        match = re.fullmatch(
            r"fixed clear failure job=(\d+) index=(\d+) arm=([AB]) plane=(output|scene) "
            r"mismatch=(\d+) peak=(\d+) perArm=8 movingA=(\d+) movingB=(\d+) "
            r"movingMismatch=(\d+) stableSplit=(\d+) stableVsLive=(\d+)", line.strip())
        if not match:
            raise ValueError("malformed clear failure probe")
        job, index, arm, plane, *values = match.groups()
        key = int(job), int(index), arm
        if not result:
            result.update(job=key[0], index=key[1], arm=arm, repeats_per_arm=8)
        if key != (result["job"], result["index"], result["arm"]) or plane in result:
            raise ValueError("mismatched clear failure probes")
        mismatch, peak, a, b, overlap, split, live = map(int, values)
        if (not key[0] or peak > 255 or bool(mismatch) != bool(peak) or mismatch > 921600
                or max(a, b) + split + live > 921600 or overlap > min(a+b, mismatch)):
            raise ValueError("inconsistent clear failure counts")
        result[plane] = dict(mismatch=mismatch, peak=peak, moving_a=a, moving_b=b,
                             moving_mismatch=overlap, stable_split=split, stable_vs_live=live)
    if result and ("output" not in result or "scene" not in result or
                   not (result["output"]["mismatch"] or result["scene"]["mismatch"])):
        raise ValueError("incomplete clear failure comparison")
    return result or None


ALPHA_ARMS = "OGUH"
ALPHA_PAIRS = ("OG", "OU", "OH", "GU", "GH", "UH")


def alpha_frame(take, job, groups, commands, sample_count):
    if sample_count not in (1, 2):
        raise ValueError("Unexpected alpha sample count")
    planes = ("scene", "output", "s0", "s1") if sample_count == 2 else ("scene", "output")
    samples = {arm: [] for arm in ALPHA_ARMS}
    pairs = {}
    variants = set()
    order = ("OGHU", "GUOH", "UHGO", "HOUG")
    for i in range(1 + 2 * groups):
        for arm in (order[(i-1) % len(order)] if i else ALPHA_ARMS):
            row = take(rf"fixed alpha={job} round={i} arm={arm} variants=(\d+) ms=(\d+\.\d+) "
                       r"scene=(\d+) output=(\d+) sceneLive=(\d+) outputLive=(\d+)")
            variants.add(int(row[1]))
            ms = float(row[2])
            counts = list(map(int, row.groups()[2:]))
            if max(counts) > 921600 or not 0 < ms < 1000 or (not i and any(counts[:2])):
                raise ValueError("Invalid alpha replay sample")
            sample = dict(zip(("scene", "output", "scene_live", "output_live"), counts), ms=ms)
            if sample_count == 2:
                ms_row = take(rf"fixed alphaMS={job} round={i} arm={arm} s0=(\d+) s1=(\d+) live0=(\d+) live1=(\d+)")
                values = list(map(int, ms_row.groups()))
                if max(values) > 921600 or (not i and any(values[:2])):
                    raise ValueError("Invalid alpha MSAA sample")
                sample.update(zip(("s0", "s1", "s0_live", "s1_live"), values))
                if sample["scene"] > sample["s0"] + sample["s1"] or sample["scene_live"] > sum(values[2:]):
                    raise ValueError("Alpha resolve changed outside sample differences")
            if i:
                for plane in planes:
                    key = plane + "_live"
                    a, b = samples[arm][0][key], sample[key]
                    if not abs(a-b) <= sample[plane] <= a+b:
                        raise ValueError("Inconsistent alpha repeat distances")
            samples[arm].append(sample)
    if len(variants) != 1 or max(variants) > commands:
        raise ValueError("Alpha variant count changed")
    for pair in ALPHA_PAIRS:
        row = take(rf"fixed alphaPair={job} pair={pair} scene=(\d+) scenePeak=(\d+) output=(\d+) outputPeak=(\d+)"
                   r" stableScene=(\d+) stableOutput=(\d+)")
        item = dict(zip(("scene", "scene_peak", "output", "output_peak", "stable_scene", "stable_output"),
                        map(int, row.groups())))
        if sample_count == 2:
            ms_row = take(rf"fixed alphaMSPair={job} pair={pair} s0=(\d+) s1=(\d+) stable0=(\d+) stable1=(\d+)")
            item.update(zip(("s0", "s1", "stable_s0", "stable_s1"), map(int, ms_row.groups())))
            if item["scene"] > item["s0"] + item["s1"]:
                raise ValueError("Alpha resolve split outside sample differences")
        for plane in planes:
            a, b = (samples[arm][0][plane + "_live"] for arm in pair)
            peak = item.get(plane + "_peak")
            stable = item["stable_" + plane]
            moving = sum(s[plane] for arm in pair for s in samples[arm])
            if (not 0 <= item[plane] - stable <= moving
                    or not abs(a-b) <= item[plane] <= min(a+b, 921600)
                    or (peak is not None and (peak > 255 or bool(peak) != bool(item[plane])))):
                raise ValueError("Inconsistent alpha arm distances")
        pairs[pair] = item
    for triangle in (("OG", "OU", "GU"), ("OG", "OH", "GH"), ("OU", "OH", "UH"), ("GU", "GH", "UH")):
        for key in (*planes, "scene_peak", "output_peak"):
            distances = [pairs[p][key] for p in triangle]
            if 2*max(distances) > sum(distances):
                raise ValueError("Inconsistent alpha triangle")
    take(rf"fixed end={job} sceneBindings=1")
    return dict(variants=variants.pop(), samples=samples, pairs=pairs)


def alpha_receipt(anchor, frames):
    covered = [f for f in frames if f["variants"]]
    if not covered:
        raise ValueError("No paired alpha pipeline in the requested window")
    summary = {}
    for arm in ALPHA_ARMS:
        repeats = [s for f in covered for s in f["samples"][arm][1:]]
        summary[arm] = dict(repeats=len(repeats),
                            varying=sum(bool(s["scene"]) for s in repeats),
                            scene=sum(s["scene"] for s in repeats),
                            output=sum(s["output"] for s in repeats))
        if "s0" in repeats[0]:
            summary[arm].update(s0=sum(s["s0"] for s in repeats), s1=sum(s["s1"] for s in repeats),
                                sample_changes=sum(bool(s["s0"] or s["s1"]) for s in repeats),
                                hidden=sum(bool((s["s0"] or s["s1"]) and not s["scene"]) for s in repeats))
    distances = {}
    for pair in ALPHA_PAIRS:
        rows = [f["pairs"][pair] for f in covered]
        distances[pair] = {key: (max if key.endswith("_peak") else sum)(s[key] for s in rows)
                           for key in rows[0]}
    return dict(anchor=anchor, frames=frames, covered=len(covered), repeat_summary=summary, distances=distances)


PROJECTION_CONTROLS = ("projection", "projection-post")


def fixed_receipt(lines, window, control=None, *, samples=1):
    """Accept every requested job, including the no-ray A/A controls, or fail."""
    start, stride, count, groups = window
    depth = control in ("depth", "depth-aa")
    events = []
    direct = Counter()
    for line in lines:
        if line.startswith("fixed "):
            events.append(line.strip())
        if m := re.match(r"VideoOut guest-eop job=(\d+) .*?directMatch=(\d+)\b", line):
            direct[int(m[1])] += 1 if m[2] == "1" else 2
    stream = deque(events)

    def take(pattern):
        text = stream.popleft() if stream else ""
        if not (match := re.fullmatch(pattern, text)):
            raise ValueError(f"incomplete or invalid fixed replay at {text!r}, expected {pattern}")
        return match

    anchor = int(take(rf"fixed anchor=(\d+) start={start} stride={stride} count={count} groups={groups}")[1])
    order = "AB" + "".join("BAAB" if i % 2 else "ABBA" for i in range(groups))
    graph_order = order if control == "graph" else None
    if control in ("isolate", "origin", "verify", "graph", "depth-aa"):
        order = ("RA" if control in ("isolate", "origin") else "AA") * (1 + 2*groups)
    frames = []
    for k in range(count):
        job = anchor + start + k * stride
        header = take(rf"fixed frame={job} commands=(\d+) buffers=(\d+) passes=(\d+) draws=(\d+) "
                      r"dispatches=(\d+) writes=(\d+)")
        commands, buffers, passes, draws, dispatches, writes = map(int, header.groups())
        if direct[job] != 1 or not all((buffers, passes, draws, writes)) or commands < draws + passes + dispatches:
            raise ValueError(f"missing complete frame or unique direct output for job {job}")
        if control == "alpha":
            frames.append(dict(job=job, draws=draws, **alpha_frame(take, job, groups, commands, samples)))
            continue
        timings = []
        variants = set()
        restored = set()
        raw = []
        if control == "clear":
            planes = take(rf"fixed planes={job} passes=(\d+) samples=(\d+)")
            probed, plane_samples = map(int, planes.groups())
        for i, arm in enumerate(order):
            if arm == "R":
                row = take(rf"fixed raw={job} index={i} repeat=(\d+) live=(\d+) sceneRepeat=(\d+) sceneLive=(\d+)")
                repeat, live, scene_repeat, scene_live = map(int, row.groups())
                if max(repeat, live, scene_repeat, scene_live) > 921600 or (not i and (repeat or scene_repeat)):
                    raise ValueError("invalid original pixel counts")
                # The first replay, current replay and live frame share
                # the same pixel positions. Enforce the triangle bounds
                # separately for scene storage and the postprocessed image.
                if raw:
                    for current, first, delta in ((live, raw[0]["live"], repeat),
                                                  (scene_live, raw[0]["scene_live"], scene_repeat)):
                        if not abs(first-current) <= delta <= first+current:
                            raise ValueError("inconsistent original pixel distances")
                raw.append(dict(repeat=repeat, live=live, scene_repeat=scene_repeat, scene_live=scene_live))
                continue
            if graph_order:
                state = take(rf"fixed graph={job} index={i} state=(\d+) tables=(\d+)")
                counts = tuple(map(int, state.groups()))
                if graph_order[i] == "B":
                    if not 0 < counts[0] <= 2*draws or counts[1] > commands:
                        raise ValueError("missing or invalid graph state control")
                    restored.add(counts)
                elif counts != (0, 0):
                    raise ValueError("state restored on unmodified graph arm")
            row = take(rf"fixed sample={job} index={i} arm={arm} variants=(\d+) ms=(\d+\.\d+) equal=921600")
            variants.add(int(row[1]))
            ms = float(row[2])
            if not 0 < ms < 1000:
                raise ValueError("invalid GPU feedback")
            timings.append(ms)
        if control == "clear":
            row = take(rf"fixed clear={job} single=(\d+) double=(\d+) rawScene=(\d+)")
            single, double, checked = map(int, row.groups())
            take(rf"fixed end={job} sceneBindings=1")
            if (samples not in (1, 2) or (samples == 1 and double) or variants != {single+double}
                    or probed != single+double or probed > min(passes, draws)
                    or bool(probed) != bool(plane_samples) or plane_samples < single+2*double
                    or checked != len(order)*921600):
                raise ValueError(f"inconsistent folded clear comparison for job {job}")
        elif depth:
            row = take(rf"fixed depth={job} resolves=(\d+) motion=(\d+) linear=(\d+) bytes=(\d+) colorViews=(\d+) samples=(\d+) kept=(\d+)")
            resolves, motion, linear, checked, views, source_samples, kept = map(int, row.groups())
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            total = motion + linear
            if samples not in (1, 2) or source_samples != (samples if total else 0):
                raise ValueError(f"unexpected depth sample count for job {job}")
            if kept + resolves > dispatches or (kept and samples != 2):
                raise ValueError(f"invalid retained depth extraction count for job {job}")
            if (views != 3*binds or variants != {total} or total > min(passes, draws) or resolves > min(total, dispatches)
                    or checked != (motion*640*360 + linear*1280*720)*9):
                raise ValueError(f"inconsistent direct depth comparison for job {job}")
        elif control in ("resolve", "shadow"):
            row = take(rf"fixed {control}={job} fused=([01]) bytes=(\d+) colorViews=(\d+) across=([01])")
            fused, checked, views, across = map(int, row.groups())
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            if (samples != 2 or views != 3*binds or fused != binds or variants != {fused}
                    or (control == "shadow" and across) or 2*fused > passes or fused > draws or across > min(fused, buffers-1)
                    or checked != fused*1280*720*4):
                raise ValueError(f"inconsistent scene resolve comparison for job {job}")
        elif control == "composite":
            row = take(rf"fixed composite={job} resolves=([01]) bytes=(\d+) colorViews=(\d+)")
            resolves, checked, views = map(int, row.groups())
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            if (samples != 2 or views != 3*binds or resolves != binds or variants != {resolves}
                    or resolves > min(dispatches, passes, draws) or checked != resolves*1280*720*8):
                raise ValueError(f"inconsistent composite depth comparison for job {job}")
        elif control in FIXED_POST_BYTES:
            name = "copies" if control == "grade" else "joins"
            suffix = r" indexed=([01]) dual=([01])" if control == "particles" else ""
            row = take(rf"fixed {control}={job} {name}=([01]) bytes=(\d+) colorViews=(\d+)" + suffix)
            changes, checked, views, *steps = map(int, row.groups())
            if steps:
                indexed, dual = steps
                if not dual <= indexed <= changes or draws < 2*changes + indexed:
                    raise ValueError(f"invalid particle boundaries for job {job}")
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            if control == "fills" and changes and draws < 2:
                raise ValueError(f"missing fill strips for job {job}")
            if control == "particle-depth" and changes and draws < 3:
                raise ValueError(f"missing depth or color strips for job {job}")
            if views != 3*binds or variants != {changes} or checked != changes*FIXED_POST_BYTES[control]:
                raise ValueError(f"inconsistent {control} comparison for job {job}")
            if control == "exposure" and changes and min(passes, draws) < 2:
                raise ValueError(f"missing exposure reductions for job {job}")
            if control == "output" and changes and min(buffers, passes, draws) < 2:
                raise ValueError(f"missing split output passes for job {job}")
        elif control in PROJECTION_CONTROLS:
            row = take(rf"fixed projection={job} joins=(\d+) prefix=(\d+) samples=([12]) bytes=(\d+) colorViews=(\d+)")
            joins, prefix, planes, checked, views = map(int, row.groups())
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            if (variants != {joins} or joins > passes or prefix < joins or prefix + joins > draws
                    or bool(joins) != bool(prefix) or planes != samples
                    or views != (3*binds if control == "projection-post" else 0)
                    or checked != joins*(2048*2048*5 + samples*1280*720*4)):
                raise ValueError(f"inconsistent projection split for job {job}")
        elif control == "motion":
            row = take(rf"fixed motion={job} joins=(\d+) bytes=(\d+) inputs=(\d+),(\d+),(\d+)")
            joins, checked, *inputs = map(int, row.groups())
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            if (variants != {joins} or joins != sum(inputs) or joins > passes
                    or 2*joins > draws or checked != joins*640*360*9):
                raise ValueError(f"inconsistent motion attachment checks for job {job}")
        elif control == "loads":
            keys = ("fill", "motion", "depth", "output", "composite", "rays", "filters")
            row = take(rf"fixed loads={job}" + "".join(rf" {key}=(\d+)" for key in keys) + r" checked=(\d+)")
            loads = dict(zip(keys, map(int, row.groups()[:-1]), strict=True))
            checked = int(row.groups()[-1])
            total = sum(loads.values())
            binds = int(take(rf"fixed end={job} sceneBindings=([01])")[1])
            if (variants != {total} or total > passes or checked < total + loads["composite"]
                    or loads["composite"] > binds or bool(total) != bool(checked) or (binds and not total)):
                raise ValueError(f"inconsistent load action counts for job {job}")
        elif control == "origin":
            samplers = []
            tested = 0
            while stream and stream[0].startswith("fixed sampler="):
                row = take(rf"fixed sampler={job} slot=(\d+) original=(\d+) limited=(\d+) "
                           r"originalCommon=(\d+) limitedCommon=(\d+) split=(\d+)")
                slot, original, limited, common_a, common_b, split = map(int, row.groups())
                if (slot >= 32 or (samplers and slot <= samplers[-1]["slot"])
                        or max(original, limited) > 4 or split > 921600
                        or (common_a and not original) or (common_b and not limited)):
                    raise ValueError(f"inconsistent sampler control for job {job}")
                tested |= 1 << slot
                samplers.append(dict(slot=slot, original=original, limited=limited,
                                     original_common=common_a, limited_common=common_b, split=split))
            keys = ("products", "pass", "slot", "width", "height", "format", "delta", "draws", "hit",
                    "before", "after", "vs", "ps", "images", "mips", "bc", "scene", "unique", "common", "tested")
            pattern = rf"fixed origin={job}" + "".join(
                rf" {key}=([0-9a-f]{{16}})" if key in ("vs", "ps") else rf" {key}=(\d+)" for key in keys)
            origin = {key: value if key in ("vs", "ps") else int(value)
                      for key, value in zip(keys, take(pattern).groups())}
            take(rf"fixed end={job} sceneBindings=1")
            w, h, hit = origin["width"], origin["height"], origin["hit"]
            varied = bool(origin["delta"])
            distances = [s["scene_live"] for s in raw]
            if (bool(origin["products"]) != any(distances)
                    or not max(distances) <= origin["unique"] <= min(921600, sum(distances))
                    or origin["scene"] not in (0, 1) or (origin["scene"] and (w, h) != (1280, 720))
                    or origin["common"] > min(origin["unique"], 4*origin["after"])*origin["scene"]
                    or (not varied and any((w, h, origin["slot"], origin["format"])))
                    or origin["products"] > 8*passes or origin["pass"] > passes or origin["slot"] >= 8
                    or varied != bool(origin["pass"]) or varied != bool(w and h and origin["format"])
                    or (varied and not origin["products"])
                    or max(origin[k] for k in ("before", "after", "delta")) > w*h
                    or not hit <= origin["draws"] <= draws or (hit and not varied)
                    or bool(hit) != bool(origin["draws"]) or origin["images"] >= 2**32
                    or (origin["mips"] | origin["bc"]) & ~origin["images"]
                    or (not hit and any(int(origin[k], 16) if k in ("vs", "ps") else origin[k]
                                        for k in ("before", "after", "vs", "ps", "images")))):
                raise ValueError(f"inconsistent origin probe for job {job}")
            origin["adjacent_change"] = not origin["before"] and bool(origin["after"])
            origin["matched_change"] = origin["adjacent_change"] and bool(origin["common"])
            if (tested != origin["tested"] or (tested and not origin["matched_change"])
                    or any(max(s["original_common"], s["limited_common"]) > origin["common"] for s in samplers)):
                raise ValueError(f"unmatched sampler probe for job {job}")
            origin["samplers"] = samplers
        else:
            take(rf"fixed end={job} sceneBindings=1")
        if control in ("isolate", "origin", "verify", "graph"):
            if variants != {0}:
                raise ValueError("unexpected ray pipeline during scene control")
            frames.append(dict(job=job, draws=draws, raw=raw))
            if control == "origin":
                frames[-1]["origin"] = origin
            if graph_order:
                if len(restored) != 1:
                    raise ValueError("inconsistent graph control across repetitions")
                state, tables = restored.pop()
                frames[-1].update(restored_state=state, split_tables=tables)
            continue
        if control == "depth-aa":
            frames.append(dict(job=job, draws=draws, resolves=resolves, motion=motion, linear=linear, color_views=views, source_samples=source_samples, kept_depth=kept,
                               variants=total, attachment_bytes=checked, scene_bindings=binds))
            continue
        if control not in ("clear", "composite", "resolve", "shadow", "loads", *PROJECTION_CONTROLS, "motion", "depth", *FIXED_POST_BYTES) and (
                len(variants) != 1 or not variants <= {0, 5}):
            raise ValueError(f"inconsistent or incomplete ray pipeline sequence for job {job}")
        pairs = []
        for i in range(2, len(order), 4):
            pairs.append([statistics.mean(timings[j] for j in range(i, i+4) if order[j] == arm) for arm in "AB"])
        frames.append(dict(job=job, commands=commands, buffers=buffers, passes=passes, draws=draws,
                           dispatches=dispatches, writes=writes, variants=variants.pop(), times_ms=timings,
                           a_ms=statistics.mean(a for a, b in pairs), b_ms=statistics.mean(b for a, b in pairs),
                           paired_saved_ms=statistics.median(a-b for a, b in pairs)))
        if control == "clear":
            frames[-1].update(single_clears=single, double_clears=double, plane_samples=plane_samples, raw_scene_pixels=checked)
        elif control == "depth":
            frames[-1].update(resolves=resolves, motion=motion, linear=linear, color_views=views, source_samples=source_samples, kept_depth=kept,
                              attachment_bytes=checked, scene_bindings=binds)
        elif control in ("resolve", "shadow"):
            frames[-1].update(fused=fused, across_commit=across, color_views=views,
                              attachment_bytes=checked, scene_bindings=binds)
        elif control == "composite":
            frames[-1].update(resolves=resolves, color_views=views, attachment_bytes=checked, scene_bindings=binds)
        elif control in FIXED_POST_BYTES:
            frames[-1].update(color_views=views, attachment_bytes=checked, scene_bindings=binds)
            if steps:
                frames[-1].update(indexed=indexed, dual=dual)
        elif control in PROJECTION_CONTROLS:
            frames[-1].update(prefix_draws=prefix, color_views=views, attachment_bytes=checked, scene_bindings=binds)
        elif control == "motion":
            frames[-1].update(motion_inputs=inputs, attachment_bytes=checked, scene_bindings=binds)
        elif control == "loads":
            frames[-1].update(loads=loads, attachment_pixels=checked, scene_bindings=binds)
    if stream:
        raise ValueError("unexpected extra fixed replay records")
    if control == "alpha":
        return alpha_receipt(anchor, frames)

    if control in ("isolate", "origin", "verify", "graph"):
        repeats = [r for f in frames for r in f["raw"][1:]]
        raw = [r for f in frames for r in f["raw"]]
        diagnosis = {}
        if control == "origin":
            probes = [f["origin"] for f in frames]
            diagnosis["origin_summary"] = dict(
                stable_jobs=sum(not p["products"] for p in probes),
                unreproduced_jobs=sum(bool(p["products"]) and not p["delta"] for p in probes),
                varying_jobs=sum(bool(p["delta"]) for p in probes),
                adjacent_jobs=sum(p["adjacent_change"] for p in probes),
                matched_jobs=sum(p["matched_change"] for p in probes),
                unique_pixels=sum(p["unique"] for p in probes),
                matched_pixels=sum(p["common"] for p in probes if p["matched_change"]))
        return dict(anchor=anchor, order=graph_order or order, frames=frames, **diagnosis,
                    verified_pixels=order.count("A")*count*921600, raw_repeats=len(repeats),
                    changed_repeats=sum(bool(r["repeat"]) for r in repeats),
                    changed_pixels=sum(r["repeat"] for r in repeats),
                    scene_changed_repeats=sum(bool(r["scene_repeat"]) for r in repeats),
                    scene_changed_pixels=sum(r["scene_repeat"] for r in repeats),
                    live_pixels_different=sum(r["live"] for r in raw),
                    scene_live_pixels_different=sum(r["scene_live"] for r in raw),
                    output_only_live=sum(bool(r["live"] and not r["scene_live"]) for r in raw),
                    output_only_repeats=sum(bool(r["repeat"] and not r["scene_repeat"]) for r in repeats))

    if control == "clear" and not any(f["double_clears" if samples == 2 else "single_clears"] for f in frames):
        raise ValueError("no folded clear at requested sample count")
    if depth and not any(f["resolves"] and f["motion"] and f["linear"] and f["scene_bindings"] for f in frames):
        raise ValueError("no depth resolve with both scene consumers")
    if control == "depth-aa":
        return dict(anchor=anchor, order=order, frames=frames, verified_pixels=len(order)*count*921600)
    if control in ("resolve", "shadow") and not any(f["fused"] for f in frames):
        raise ValueError("no scene resolve to fuse")
    if control == "composite" and not any(f["resolves"] for f in frames):
        raise ValueError("no composite depth extraction in a scene")
    if control in FIXED_POST_BYTES and not any(f["variants"] and f["scene_bindings"] for f in frames):
        raise ValueError(f"no eligible {control} pass in a scene")
    if control == "particles" and not any(f["indexed"] and f["scene_bindings"] for f in frames):
        raise ValueError("no joined particle draws in a scene")
    if control in PROJECTION_CONTROLS and not any(f["variants"] and f["scene_bindings"] for f in frames):
        raise ValueError("no projection split avoided in a scene")
    if control == "motion" and not any(f["variants"] and f["scene_bindings"] for f in frames):
        raise ValueError("no joined motion pass in a scene")
    if control == "loads" and not any(frame["scene_bindings"] for frame in frames):
        raise ValueError("no main scene in load comparison")

    def aggregate(rows):
        if not rows:
            return None
        a = statistics.mean(f["a_ms"] for f in rows)
        b = statistics.mean(f["b_ms"] for f in rows)
        return dict(frames=len(rows), timed_per_arm=len(rows)*groups*2, a_ms=a, b_ms=b, saved_ms=a-b,
                    time_reduction_pct=100*(a-b)/a, gpu_rate_delta_pct=100*(a/b-1),
                    median_paired_saved_ms=statistics.median(f["paired_saved_ms"] for f in rows),
                    faster_frames=sum(f["b_ms"] < f["a_ms"] for f in rows))

    result = dict(anchor=anchor, order=order, warmup_per_frame=2, verified_pixels=len(order)*count*921600,
                  all_frames=aggregate(frames), active=aggregate([f for f in frames if f["variants"]]),
                  control=aggregate([f for f in frames if not f["variants"]]), frames=frames)
    if control == "particles":
        # Both colors and Z were inspected even when no indexed draw joined.
        result["particle_passes"] = dict(
            fills_only=aggregate([f for f in frames if f["variants"] and not f["indexed"]]),
            single_only=aggregate([f for f in frames if f["indexed"] and not f["dual"]]),
            dual=aggregate([f for f in frames if f["dual"]]))
    return result


def fixed_environment(binary, shaders, pair, variant, config):
    if b"G3_FIXED_REPLAY" not in binary.read_bytes():
        raise ValueError("fixed replay requires G3_EOP_PROBE_BUILD=1")
    env = dict(G3_EOP_TRACE="1", G3_FIXED_REPLAY=":".join(map(str, config)), DM_NVN_SUB_MERGE="0",
               G3_SCENE_SIZE="1280x720", G3_SCENE_DYNAMIC="0", G3_TEST_VIEWPORT="1280x720")
    original = plistlib.loads(pair.read_bytes())
    images = [(shaders, original)]
    if variant:
        image, other_pair = (Path(name).resolve(strict=True) for name in variant)
        grey = plistlib.loads(other_pair.read_bytes())
        for key in ("programs", "display", "native", "functions"):
            if original[key] != grey[key]:
                raise ValueError(f"fixed replay package mismatch in {key}")
        if original["library"] == grey["library"]:
            raise ValueError("fixed replay needs a different guest library")
        images.append((image, grey))
        env.update(G3_RAY_LIBRARY=str(image), G3_FIXED_PAIR=str(other_pair))
    for path, pins in images:
        if file_sha256(path) != pins["shader_image_sha256"].hex():
            raise ValueError(f"fixed replay package hash mismatch: {path}")
    return env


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


def graph_readbacks(lines):
    clears = {}
    images = []
    depth = 0
    for line in lines:
        if line.startswith("Metal 4 guest readback:"):
            row = re.fullmatch(r"Metal 4 guest readback: slot=(\d+) pixels=(\d+) BGRA=0", line.strip())
            if not row or int(row[1]) >= 16 or not int(row[2]) or int(row[1]) in clears:
                raise ValueError("invalid clear readback")
            clears[int(row[1])] = int(row[2])
        elif line.startswith("Metal 4 texture readback:"):
            row = re.fullmatch(r"Metal 4 texture readback: slot=(\d+) pixels=(\d+) red range (\d+)\.\.(\d+)", line.strip())
            if not row or int(row[1]) >= 16 or not int(row[2]) or not int(row[3])+20 < int(row[4]) <= 255:
                raise ValueError("invalid texture readback")
            images.append(dict(slot=int(row[1]), pixels=int(row[2]), low=int(row[3]), high=int(row[4])))
        elif line.startswith("Metal 4 MSAA readback"):
            if line.strip() != "Metal 4 MSAA readback depth=1 stencil=255":
                raise ValueError("incorrect depth or stencil readback")
            depth += 1
    if not clears or len(images) != 1 or depth != 2:
        raise ValueError("incomplete GPU readback probes")
    return dict(clear_pixels=clears, texture=images[0], depth_checks=depth)


def graph_samples(lines, expected):
    pattern = re.compile(r"G3 guest 2x surfaces use ([12]) host samples")
    samples = [int(hit[1]) for line in lines if (hit := pattern.fullmatch(line.strip()))]
    if len(samples) != 1 or (expected and expected != samples[0]):
        raise ValueError("missing or inconsistent Metal sample count")
    return samples[0]


def battle_graph_environment(height, window):
    # The window accepts Play presets only. Headless replay can also set
    # the exact size. Anchor to guest submissions when the pass count changes.
    height = height or 720
    return dict(G3_FRAME_GRAPH="battle", G3_EOP_TRACE="1", DM_NVN_GPUPROF="0",
                G3_SCENE_SIZE=f"{height}p" if window else f"{height*16//9}x{height}",
                G3_SCENE_DYNAMIC="0", G3_TEST_VIEWPORT="1280x720")


def battle_graph_window(lines):
    rows = [line.strip() for line in lines if line.startswith("battle graph ")]
    hit = re.fullmatch(r"battle graph anchor=(\d+) first=(\d+) last=(\d+)", rows[0]) if len(rows)==1 else None
    if not hit:
        raise ValueError("missing or duplicate battle graph trigger")
    anchor, first, last = map(int, hit.groups())
    if anchor < 1900 or first != anchor + 675 or last != first + 5:
        raise ValueError("inconsistent battle graph trigger")
    return anchor, first


GRAPH_MODES = {"observe": 1, "mixed": 2, "strict": 3}


def video_graph_receipt(lines, mode):
    keys = "mode published blank blit gamma native ring reused_commands rebound_sets".split()
    last = dict.fromkeys(keys, 0)
    pattern = re.compile("video-graph" + "".join(rf" {key}=(\d+)" for key in keys))
    for line in lines:
        if not line.startswith("video-graph "):
            continue
        m = pattern.fullmatch(line.rstrip())
        if not m:
            raise ValueError("invalid VideoOut graph receipt")
        row = dict(zip(keys, map(int, m.groups()), strict=True))
        n = row["published"]
        if (row["mode"] != GRAPH_MODES[mode]
                or n != last["published"] + 60
                or n != row["blank"] + row["blit"] + row["gamma"]
                or row["ring"] not in (0, n)
                or (last["published"] and bool(row["ring"]) != bool(last["ring"]))
                or row["native"] != (n if mode != "observe" else 0)
                or row["reused_commands"] != (n - 1 if mode != "observe" and not row["ring"] else 0)
                or row["rebound_sets"] > min(row["native"], max(0, row["gamma"] - 1))
                or row["rebound_sets"] - last["rebound_sets"] > row["gamma"] - last["gamma"]
                or any(v < last[k] for k, v in row.items())):
            raise ValueError("inconsistent VideoOut graph receipt")
        last = row
    if not last["gamma"]:
        raise ValueError("missing VideoOut gamma path")
    return last


def render_graph_receipt(lines, mode, *, control=None, readback=False):
    fields = set("mode ops geometry eligible native changes post native_post joined output_pairs exposure_pairs fill_pairs particle_passes particle_depth_passes keep_projection projection_joins direct_z1 direct_z2 grade_fetch composite_z2 reuse_enabled filter native_filter "
                 "raw war waw no_blend no_stencil visible indirect feedback copy ambient volume embedded native_dispatch "
                 "snapshot color_resolve resolve_stores resolve_hits shadow_stores shadow_hits depth_resolve scanout scanout_hits migrate temporal_depth temporal_hits native_internal preserved reused clears folded standalone depth_sync native_clear native_sync clear_reuse "
                 "queries releases dma native_dma dma_direct dma_fills flushes delivered draw_packets conditional culled passed disabled gpu_predicated "
                 "dispatch_packets empty_dispatch dma_packets empty_dma no_work jobs final".split())
    previous = None
    for line in lines:
        if line[21:].startswith("render-graph ") and re.fullmatch(r"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z ", line[:21]):
            line = line[21:]  # MobileLog writes exactly one UTC timestamp per host record.
        if not line.startswith("render-graph "):
            continue
        row = dict((k, int(v)) for k, v in (item.split("=") for item in line.split()[1:]))
        if len(line.split()) != len(fields)+1 or row.keys() != fields or min(row.values()) < 0:
            raise ValueError("invalid render graph fields")
        dispatches = sum(row[key] for key in ("copy", "ambient", "volume", "embedded"))
        internal = sum(row[key] for key in ("snapshot", "color_resolve", "depth_resolve", "scanout", "migrate", "temporal_depth"))
        depth = row["clears"] + row["depth_sync"]
        events = sum(row[key] for key in ("queries", "releases", "dma", "flushes", "no_work"))
        delta = row["jobs"] - (previous["jobs"] if previous else 0)
        if ((previous and previous["final"]) or not row["jobs"] or row["final"] not in (0, 1) or
                (not row["final"] and delta != 60) or
                (row["final"] and (not 0 <= delta < 60 or row["delivered"] != row["releases"])) or
                row["draw_packets"] != row["geometry"] + row["post"] + depth + row["culled"] or
                row["conditional"] != sum(row[k] for k in ("culled", "passed", "disabled", "gpu_predicated")) or
                row["conditional"] > row["draw_packets"] or row["gpu_predicated"] != row["indirect"] or
                row["dispatch_packets"] != dispatches + row["empty_dispatch"] or
                row["native_dma"] != (row["dma"] if mode != "observe" else 0) or
                row["dma_direct"] > row["native_dma"] or row["dma"] > row["flushes"] or
                row["dma_direct"] + row["dma_fills"] > row["dma"] or
                row["dma_packets"] != row["dma"] + row["empty_dma"] or
                row["no_work"] != row["culled"] + row["empty_dispatch"] + row["empty_dma"] or
                row["delivered"] > row["releases"] or
                row["clears"] != row["folded"] + row["standalone"] or
                row["native_clear"] != (row["clears"] if mode != "observe" else 0) or
                row["native_sync"] != (row["depth_sync"] if mode != "observe" else 0) or
                row["clear_reuse"] != (max(0, row["standalone"]-1) if mode != "observe" else 0) or
                row["mode"] != GRAPH_MODES[mode] or
                (mode == "strict" and (row["native"] != row["geometry"] + row["post"]
                                       or row["native_post"] != row["post"]
                                       or row["native_filter"] != row["filter"])) or
                not 0 <= row["native"] <= row["eligible"] <= row["geometry"]+row["post"] == row["ops"]-dispatches-internal-depth-events or
                row["native_internal"] != (internal if mode != "observe" else 0) or
                row["temporal_hits"] > (max(0, row["temporal_depth"]-1) if mode != "observe" else 0) or
                (previous and row["temporal_hits"]-previous["temporal_hits"] > row["temporal_depth"]-previous["temporal_depth"]) or
                row["scanout_hits"] > (max(0, row["scanout"]-1) if mode != "observe" else 0) or
                (previous and row["scanout_hits"]-previous["scanout_hits"] > row["scanout"]-previous["scanout"]) or
                row["reuse_enabled"] not in (0, 1) or (mode == "observe" and row["reuse_enabled"]) or
                (previous and previous["reuse_enabled"] != row["reuse_enabled"]) or
                (not row["reuse_enabled"] and row["reused"]) or
                row["resolve_hits"] > row["resolve_stores"] or row["shadow_hits"] > row["shadow_stores"] or
                row["resolve_stores"] + row["shadow_stores"] > min(row["color_resolve"], row["geometry"]) or
                (mode == "observe" and (row["resolve_stores"] or row["shadow_stores"])) or
                row["composite_z2"] > row["native"] - row["native_post"] or
                row["composite_z2"] + row["grade_fetch"] + row["preserved"] > row["geometry"] or
                row["reused"] > min(row["preserved"], row["snapshot"]) or
                row["preserved"] > min(row["geometry"], row["snapshot"]+row["color_resolve"]) or
                row["native_dispatch"] != (dispatches if mode != "observe" else 0) or
                row["native"] != (row["eligible"] if mode != "observe" else 0) or
                2*(row["output_pairs"]+row["exposure_pairs"]+row["fill_pairs"]) > row["post"] or
                row["particle_depth_passes"] > min(row["fill_pairs"], row["folded"]) or
                row["particle_depth_passes"] + row["particle_passes"] > row["geometry"] or
                row["particle_passes"] > row["fill_pairs"] or
                row["keep_projection"] not in (0, 1) or (mode=="observe" and row["keep_projection"]) or
                (previous and previous["keep_projection"]!=row["keep_projection"]) or
                row["projection_joins"] > (min(row["folded"], row["geometry"]//2) if row["keep_projection"] else 0) or
                row["direct_z1"] + row["direct_z2"] > row["post"] or row["direct_z2"] > row["native_post"] or
                (row["direct_z1"] and (row["direct_z2"] or row["composite_z2"])) or
                not 0 <= row["joined"] <= row["native_post"] <= min(row["post"], row["native"]) or
                any(row[k] > row["geometry"] for k in ("filter", "visible", "indirect")) or
                row["feedback"] > row["geometry"]+row["post"]-row["eligible"] or
                row["native"]-row["native_post"] > row["geometry"] or
                any(row[k] > row["ops"] for k in ("changes", "raw", "war", "waw")) or
                not 0 <= row["native_filter"] <= min(row["filter"], row["native"]-row["native_post"]) or
                any(not 0 <= row[k] <= row["native"] for k in ("no_blend", "no_stencil")) or
                (previous and any(v < previous[k] for k, v in row.items()))):
            raise ValueError("inconsistent render graph receipt")
        if ((readback or control == "output") and row["output_pairs"] or
                (readback or control == "exposure") and row["exposure_pairs"] or
                readback and row["fill_pairs"] or
                control == "fills" and row["particle_passes"] or
                control in ("fills", "particles") and row["particle_depth_passes"]):
            raise ValueError("merged post work on a path requiring separate encoders")
        previous = row
    if not previous or not previous["final"]:
        raise ValueError("missing terminal render graph receipt")
    if not previous["eligible"]:
        raise ValueError("no eligible render graph operation")
    return previous


def run(args):
    sender, receiver = socket.socketpair(type=socket.SOCK_DGRAM)
    with sender, receiver:
        if args.fixed_control == "clear" or (args.fixed_control in ("alpha", *PROJECTION_CONTROLS) and args.two_sample):
            shader = "clear" if args.fixed_control == "clear" else "alpha"
            with tempfile.TemporaryDirectory(prefix="fixed-probe-") as temp:
                library = Path(temp) / "probe.metallib"
                subprocess.run(["xcrun", "--sdk", "macosx", "metal", "-std=metal4.0", "-fno-fast-math",
                                Path(__file__).with_name(f"fixed_{shader}.metal").resolve(), "-o", library],
                               cwd=temp, check=True, timeout=60)
                return run_connected(args, sender, receiver, probe_library=library)
        return run_connected(args, sender, receiver)


def run_connected(args, sender, receiver, *, probe_library=None):
    binary, rom, shaders, pair, bundle = [Path(x).resolve() for x in
                                         (args.binary, args.rom, args.shaders, args.pair, args.bundle)]
    for p in (binary, rom, shaders, pair):
        if not p.is_file():
            raise ValueError(f"missing file: {p}")
    if not bundle.is_dir():
        raise ValueError(f"missing bundle directory: {bundle}")
    check_benchmark_binary(binary)
    directory = Path(args.run_dir).resolve()
    directory.mkdir(parents=True, exist_ok=True)
    if any(directory.iterdir()):
        raise ValueError("run directory must be empty; existing data was not changed")
    user = directory / "User"
    user.mkdir()
    env = benchmark_environment(user, directory, fps_limit=args.fps_limit)
    for name in getattr(args, "ps4_native_feature", ()):
        env[PS4_NATIVE_EXPERIMENT[name]] = "1"
    if args.render_graph:
        if args.render_graph == "observe":
            env["G3_GRAPH_OBSERVE"] = "1"
        else:
            env["G3_RENDER_GRAPH"] = "strict" if args.render_graph == "strict" else "1"
    if args.keep_projection or args.fixed_control in PROJECTION_CONTROLS:
        env["G3_GRAPH_PROJECTION"] = "1"
    if args.graph_reuse:
        env["G3_GRAPH_REUSE"] = "1"
    if args.tile_resolve or args.fixed_control == "shadow":
        env["G3_GRAPH_TILE_RESOLVE"] = "1"
    if args.texture_usage is not None:
        env["G3_TEXTURE_USAGE"] = args.texture_usage
    if args.trace_texture_usage:
        env["G3_TEXTURE_USAGE_TRACE"] = "1"
    if args.window:
        env['G3_MAC_WINDOW'] = '1'
        if args.graph_upscale:
            markers = [b"[graph-source]", b"[graph-reset]"]
            if args.frame_generation:
                markers.extend((b"[graph-flow]", b"[graph-reseed]", b"[graph-busy]", b"[graph-input]"))
            if args.graph_slot_pressure:
                markers.extend((b"G3_TEST_SLOT_PRESSURE", b"[graph-pending]", b"[graph-resume]", b"[graph-release-slots]"))
                env["G3_TEST_SLOT_PRESSURE"] = "%d,%d" % tuple(args.graph_slot_pressure)
            if args.graph_main_stall:
                markers.extend((b"G3_TEST_MAIN_STALL", b"[graph-stall]"))
                env["G3_TEST_MAIN_STALL"] = "%d,%d" % tuple(args.graph_main_stall)
            if args.graph_delay_reset:
                markers.append(b"G3_TEST_DELAY_RESET")
                env["G3_TEST_DELAY_RESET"] = "1"
            if args.graph_defer_picture:
                markers.extend((b"G3_TEST_DEFER_PICTURE", b"G3_TEST_DEFER_COUNT", b"[graph-recover]",
                                b"[graph-defer]"))
                env["G3_TEST_DEFER_COUNT"] = str(args.graph_defer_count or 1)
                env["G3_TEST_DEFER_PICTURE"] = str(args.graph_defer_picture)
            if args.graph_switch_height:
                markers.extend((b"G3_TEST_SCENE_SWITCH", b"[graph-phase]", b"[graph-restart]", b"[graph-migrate]", b"[graph-scaler]", b"[graph-copy]"))
                env["G3_TEST_SCENE_SWITCH"] = "1"
            image = binary.read_bytes()
            if not all(marker in image for marker in markers):
                raise ValueError("display graph requires a current Mac EOP probe build")
            del image
            env.update(G3_GRAPH_DISPLAY="1", G3_TEST_UPSCALE=args.graph_upscale,
                       G3_FRAMEGEN="1" if args.frame_generation else "0")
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
    if args.render_readback:
        env["G3_RENDER_READBACK_PROBE"] = "1"
    if args.texture_readback:
        env["G3_BENCH_TEXTURE_READBACK"] = "1"
    if args.single_sample or args.two_sample:
        env['GOW3_NO_MSAA'] = '1' if args.single_sample else '0'
    if args.capture_missing:
        env['G3_CAPTURE_MISSING'] = '1'
    if args.gpu_every:
        env["DM_NVN_GPUPROF"] = f"every:{args.gpu_every}"
    if args.ray_check or args.ray_compare:
        lib = Path(args.ray_check or args.ray_compare).resolve(strict=True)
        if not lib.is_file() or b"G3_RAY_LIBRARY" not in binary.read_bytes():
            raise ValueError("ray experiments need a local metallib and G3_EOP_PROBE_BUILD=1")
        env.update(G3_EOP_TRACE="1", G3_RAY_LIBRARY=str(lib), DM_NVN_GPUPROF="3800-5200")
        if args.ray_check:
            env["G3_RAY_CHECK"] = "1"
    if args.fixed_window:
        if probe_library:
            name = "PROJECTION" if args.fixed_control in PROJECTION_CONTROLS else args.fixed_control.upper()
            env[f"G3_FIXED_{name}_LIBRARY"] = str(probe_library)
        if args.fixed_control:
            env["G3_FIXED_CONTROL"] = args.fixed_control
        if args.fixed_control == "alpha":
            trial = args.fixed_alpha.resolve(strict=True)
            if b"G3_FIXED_ALPHA" not in binary.read_bytes() or trial.stat().st_size > 32 << 20:
                raise ValueError("Invalid alpha trial or missing Mac probe")
            bundle_data = plistlib.loads(trial.read_bytes())
            if bundle_data.get("samples") != (2 if args.two_sample else 1):
                raise ValueError("Rebuild the alpha trial for this sample count")
            for name in ("gradient", "uniform", "hoist"):
                if hashlib.sha256(bundle_data[name]).digest() != bundle_data[name + "Digest"]:
                    raise ValueError("Alpha trial library digest mismatch")
            receipts = {k: bundle_data[k].hex() for k in ("original", "gradientDigest", "uniformDigest", "hoistDigest")}
            if len(set(receipts.values())) != 4 or any(len(v) != 64 for v in receipts.values()):
                raise ValueError("Expected four distinct alpha libraries")
            env["G3_FIXED_ALPHA"] = str(trial)
        env.update(fixed_environment(binary, shaders, pair, args.fixed_rays, args.fixed_window))
    if args.frame_graph:
        if b"frame-graph.trace" not in binary.read_bytes():
            raise ValueError("--frame-graph requires G3_EOP_PROBE_BUILD=1")
        if args.frame_graph == "battle":
            if b"battle graph anchor=" not in binary.read_bytes():
                raise ValueError("binary lacks the battle graph trigger")
            env.update(battle_graph_environment(args.graph_height, args.window))
        else:
            env.update(G3_FRAME_GRAPH="1", G3_EOP_TRACE="1",
                       DM_NVN_GPUPROF=f"{args.frame_graph}-{args.frame_graph+5}")
    command = [str(binary), str(rom), str(shaders), str(pair), str(bundle), str(user)]
    env["G3_BENCH_PAD_SOCKET"] = "1"
    controller = FixedController if (args.fixed_window or args.frame_graph == "battle") and args.credits_movie else Controller
    control = controller(sender, args.frame_tolerance, credits_movie=args.credits_movie)
    switches = deque([(840, args.graph_switch_height), (1080, args.graph_height)] if args.graph_switch_height else [])
    started = time.monotonic()
    messages = queue.Queue()
    end_requested = False
    reason = None
    proc = subprocess.Popen(command, cwd=directory, env=env, stdin=receiver, stdout=subprocess.PIPE,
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
                    continue
                if line is None:
                    break
                log.write(line)
                if args.fps_limit is not None and line.startswith("Mac Play variable step:"):
                    actual = FPS_LIMIT.match(line)
                    if not actual or int(actual[1]) != args.fps_limit:
                        reason = f"unexpected Mac FPS setting, requested {args.fps_limit}, got {line.strip()}"
                        break
                control.feed(line)
                if control.error:
                    reason = control.error
                    break
                if switches and control.anchor is not None and control.frame >= control.anchor + switches[0][0]:
                    _, height = switches.popleft()
                    target = directory / "scene-size"
                    if target.exists():
                        reason = "window did not consume the previous scene request"
                        break
                    pending = target.with_suffix(".new")
                    with pending.open("x") as stream:
                        stream.write(f"{height}p\n")
                    pending.replace(target)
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
                    if args.capture_end:
                        (directory / "snapshot").touch()
                    (directory / "finish").touch()
                    end_requested = True
        finally:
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
    result.update({"pad_transport": "unix-dgram", "credits_movie": args.credits_movie,
                   "rom_bytes": rom.stat().st_size, "run_note": args.note,
                   "texture_usage_requested": args.texture_usage,
                   "texture_usage_actual": usage_selection.get("actual"),
                   "texture_usage_ok": usage_ok, "texture_usage_stats":texture_stats,
                   "trace_texture_usage":args.trace_texture_usage,
                   "gpu_encoder_sample_period": args.gpu_every, "encode_thread": args.encode_thread,
                   "sub_merge": args.sub_merge, "fps_limit_requested": args.fps_limit,
                   "pso_manifest_requested": env.get("G3_PSO_MANIFEST") == "1",
                   "pso_archive_requested": env.get("G3_PSO_ARCHIVE") == "1",
                   "diagnostic": bool(args.trace_texture_usage or args.gpu_every or args.capture_missing or args.cut_busy is not None
                                      or args.pass_split is not None or args.encode_thread is not None
                                      or args.sub_merge is not None or args.fps_limit is not None),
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
    result["fps_limit_ok"] = args.fps_limit is None or result.get("fps_limit") == args.fps_limit
    if args.ray_check or args.ray_compare:
        result.update(diagnostic=True, ray_mode="check" if args.ray_check else "compare",
                      ray_library_sha256=file_sha256(lib))
    if args.render_readback:
        result["diagnostic"] = True
        if proc.returncode == 0 and not reason:
            with (directory / "play.log").open(encoding="utf-8", errors="replace") as log:
                result["render_readbacks"] = graph_readbacks(log)
    if (args.render_graph or args.two_sample) and proc.returncode == 0 and not reason:
        with (directory / "play.log").open(encoding="utf-8", errors="replace") as log:
            result["host_samples"] = graph_samples(log, 1 if args.single_sample else 2 if args.two_sample else None)
    if args.render_graph:
        result["diagnostic"] = True
        if proc.returncode == 0 and not reason:
            with (directory / "play.log").open(encoding="utf-8", errors="replace") as stream:
                result["video_graph"] = video_graph_receipt(stream, args.render_graph)
                stream.seek(0)
                result["render_graph"] = render_graph_receipt(stream, args.render_graph,
                        control=args.fixed_control, readback=args.render_readback)
                if (result["render_graph"]["direct_z2" if result["host_samples"] == 1 else "direct_z1"] or
                        (result["host_samples"] == 1 and (result["render_graph"]["composite_z2"] or result["render_graph"]["resolve_stores"]
                                                          or result["render_graph"]["shadow_stores"]))):
                    raise ValueError("direct depth pipeline disagrees with the Metal source sample count")
                graph = result["render_graph"]
                if graph["shadow_stores"] and not (args.tile_resolve or args.fixed_control == "shadow"):
                    raise ValueError("unexpected tile resolve")
                if bool(graph["keep_projection"]) != (args.keep_projection or args.fixed_control in PROJECTION_CONTROLS):
                    raise ValueError("projection policy did not match the requested mode")
                if bool(graph["reuse_enabled"]) != args.graph_reuse:
                    raise ValueError("snapshot reuse did not match the requested mode")
                if args.graph_reuse and graph["snapshot"] > 1 and not graph["reused"]:
                    raise ValueError("multiple snapshots but no verified reuse")
    if args.fixed_window:
        if args.fixed_control == "alpha":
            result["alpha_libraries"] = receipts
        packages = [pair, Path(args.fixed_rays[1])] if args.fixed_rays else [pair]
        result.update(diagnostic=True, fixed_window=args.fixed_window, fixed_control=args.fixed_control,
                      fixed_sha256=[plistlib.loads(path.read_bytes())["shader_image_sha256"].hex()
                                    for path in packages])
        if proc.returncode == 0 and not reason:
            with (directory / "play.log").open(encoding="utf-8", errors="replace") as log:
                result["fixed_replay"] = fixed_receipt(log, args.fixed_window, args.fixed_control, samples=2 if args.two_sample else 1)
            if args.fixed_control in PROJECTION_CONTROLS and sum(f["variants"] for f in result["fixed_replay"]["frames"]) > graph["projection_joins"]:
                raise ValueError("fixed projection split missing from the graph")
            if args.render_graph and args.fixed_control in ("fills", "particles", "particle-depth"):
                frames = result["fixed_replay"]["frames"]
                counter = "particle_depth_passes" if args.fixed_control == "particle-depth" else "fill_pairs"
                if (sum(f["variants"] for f in frames) > graph[counter] or
                        sum(f.get("indexed", 0) for f in frames) > graph["particle_passes"]):
                    raise ValueError("fixed particle work missing from the render graph")
        elif args.fixed_control == "clear":
            with (directory / "play.log").open(encoding="utf-8", errors="replace") as log:
                result["clear_failure"] = clear_failure(log)
    if args.frame_graph:
        result["diagnostic"] = True
        if proc.returncode == 0 and not reason:
            if args.frame_graph == "battle":
                with (directory / "play.log").open(encoding="utf-8", errors="replace") as log:
                    result["frame_graph_anchor_job"], first = battle_graph_window(log)
                result["requested_graph_scene"] = env["G3_SCENE_SIZE"]
            else:
                first = args.frame_graph
            result["frame_graph_first_job"] = first
            if not (directory / "frame-graph.trace").is_file():
                raise ValueError("frame graph window was not reached")
    if args.graph_upscale and proc.returncode == 0 and not reason:
        if switches or (directory / "scene-size").exists():
            raise ValueError("incomplete live scene switch requests")
        with (directory / "play.log").open(encoding="utf-8", errors="replace") as stream:
            receipt = display_graph_receipt(stream, expected_frames(control.anchor), args.graph_upscale,
                                            args.frame_generation,
                                            (args.graph_height, args.graph_switch_height) if args.graph_switch_height else None,
                                            args.graph_defer_picture, args.graph_defer_count or 1,
                                            publication=args.frame_generation and args.fps_limit < 60, stall=args.graph_main_stall,
                                            pressure=args.graph_slot_pressure)
            if args.graph_switch_height:
                stream.seek(0)
                result["scene_switch_timings"] = scene_switch_timings(stream, receipt["transitions"], args.graph_delay_reset)
        if (receipt["callbacks"] != result["display"]["callbacks"] or
                receipt["originals"] + receipt["generated"] != result["display"]["confirmed"] or
                bool(receipt["depth"]) != bool(result["render_graph"]["temporal_depth"])):
            raise ValueError("display and render graph receipts disagree")
        result["display_graph"] = receipt
        result["raw_720"]["note"] = ("VideoOut source before interpolation. "
                                     "See display_graph for original and interpolated presentations.")
    result["run_ok"] = bool(result["fps_limit_ok"] and usage_ok and end_requested and proc.returncode == 0 and not reason and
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


def add_fixed_controls(parser, modes=None):
    parser.add_argument("--keep-projection", action="store_true", help="avoid optional splits in verified depth projections")
    parser.add_argument("--tile-resolve", action="store_true", help="test custom BGRA8 UNORM tile resolve with 2x MSAA")
    parser.add_argument("--graph-reuse", action="store_true", help="reuse consumed private feedback textures")
    parser.add_argument("--render-graph", choices=tuple(GRAPH_MODES),
                      help="enable the streaming render graph and check operation receipts")
    if modes is None:
        modes = parser
    choices = ["isolate", "origin", "verify", "clear", "loads", *PROJECTION_CONTROLS, "motion", "depth", "depth-aa", *FIXED_POST_BYTES, "composite", "resolve", "shadow", "graph"]
    modes.add_argument("--fixed-control", choices=choices,
                       help="isolate scene noise, trace varying color passes and draw prefixes, verify fixed inputs, restore draw state, compare folded depth clears, projection splits, color loads, motion, output, particle, fill or exposure joins, color grading, scene resolve, shadow tile resolve, composite or direct depth (depth-aa repeats the original)")
    parser.add_argument("--fixed-window", nargs=4, type=int, metavar=("OFFSET", "STRIDE", "COUNT", "GROUPS"),
                        help="jobs relative to first battle DCB, spacing, frames and ABBA quartets per frame")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="operation", required=True)
    live = sub.add_parser("run", help="run an already built Mac play-test")
    for name in ("binary", "rom", "shaders", "pair", "bundle", "run-dir"):
        live.add_argument("--" + name, required=True)
    live.add_argument("--render-readback", action="store_true",
                      help="require cleared and textured VideoOut pixels and both depth/stencil probes")
    live.add_argument("--texture-readback", action="store_true",
                      help="use ordinary VideoOut textures and getBytes for a verification control run")
    live.add_argument("--credits-movie", action="store_true",
                      help="dismiss OPENINGCREDITS.BSF before menu input on images containing the full movie")
    live.add_argument("--note", default="", help="describe this change in the local FPS ledger")
    live.add_argument("--fps-limit", type=int, choices=(0, 24, 30, 40, 48, 60, 80, 120),
                      help="set the Play source FPS ceiling, or 0 for unlocked gameplay")
    live.add_argument("--encode-thread", type=int, choices=(0, 1),
                      help="override nxnative encoder worker for a same-binary comparison")
    live.add_argument("--sub-merge", type=int, choices=(0, 1),
                      help="override nxnative submission merging for a same-binary comparison")
    live.add_argument("--frame-graph", type=lambda v: v if v == "battle" else int(v), metavar="JOB|battle",
                      help="record six GNM jobs from JOB or 675 jobs after the first battle ingress anchor")
    live.add_argument("--graph-height", type=int, choices=(360, 432, 540, 720, 1080),
                      help="scene preset for --frame-graph battle with --credits-movie (default 720)")
    rays = live.add_mutually_exclusive_group()
    rays.add_argument("--ray-check", metavar="LIB", help="compare the filter chain and composite on the same inputs")
    rays.add_argument("--ray-compare", metavar="LIB", help="time the filter chain with alternating ABBA jobs")
    rays.add_argument("--fixed-rays", nargs=2, metavar=("GREY_IMAGE", "GREY_PAIR"),
                      help="replay identical complete Metal frames using the other package's ray filters")
    rays.add_argument("--fixed-alpha", type=Path, help="compare paired array gradients and whole-quad shading from alpha_trial.py")
    add_fixed_controls(live, rays)
    live.add_argument("--gpu-every", type=int, default=0,
                      help="diagnostic run with encoder GPU timestamps every N PM4 jobs")
    live.add_argument("--window", action="store_true",
                      help="drive the Mac MTKView and require real drawable presentation times in the battle")
    live.add_argument("--graph-upscale", choices=("spatial", "temporal", "hybrid"),
                      help="trace window presentation from the completed source tickets in a battle graph")
    live.add_argument("--graph-slot-pressure", type=int, nargs=2, metavar=("PICTURE", "COUNT"),
                      help="hold three real frame generation jobs for 1–3 publication-driven inputs")
    live.add_argument("--graph-main-stall", type=int, nargs=2, metavar=("PICTURE", "MS"),
                      help="block the Mac test main thread for 200–800 ms during paired presentation")
    live.add_argument("--graph-delay-reset", action="store_true",
                      help="delay both prepared temporal switches by 150 ms to force expired pair deadlines")
    live.add_argument("--graph-defer-picture", type=int,
                      help="first Mac main-thread presentation request to suppress")
    live.add_argument("--graph-defer-count", type=int, choices=range(1, 33),
                      help="consecutive requests to suppress, verifying each original and its history")
    live.add_argument("--graph-switch-height", type=int, choices=(432, 540, 720),
                      help="switch scene height at battle +840, restore the initial preset at +1080")
    live.add_argument("--frame-generation", action="store_true",
                      help="require confirmed interpolated drawables in the traced battle window")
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
    samples = live.add_mutually_exclusive_group()
    samples.add_argument("--single-sample", action="store_true", help="use one host sample for guest 2x images")
    samples.add_argument("--two-sample", action="store_true", help="require two host samples for guest 2x images")
    live.add_argument("--capture-missing", action="store_true",
                      help="save registers for the first unhandled shader in the local run directory")
    live.add_argument("--capture-end", action="store_true", help="request one final evidence image")
    live.add_argument("--frame-tolerance", type=int, default=0, help="drift allowed in the reported reference comparison (default: exact)")
    live.add_argument("--timeout", type=float, default=1800)
    offline = sub.add_parser("analyze", help="analyze an existing play-test log without launching it")
    offline.add_argument("--log", required=True)
    offline.add_argument("--outputs", type=int, nargs=2, metavar=("FIRST", "LAST"),
                         help="measure an inclusive range of complete 60-output blocks after a verified fresh draw")
    args = parser.parse_args(argv)
    if args.operation == "analyze":
        with open(args.log, encoding="utf-8", errors="replace") as f:
            if args.outputs:
                first, last = args.outputs
                if first <= 1 or first > last or (first-1)%60 or last%60:
                    parser.error("--outputs requires complete 60-output blocks with a preceding output")
                receipt = output_receipt(f, list(range(first+59, last+1, 60)), require_previous=True)
                print(json.dumps(receipt, ensure_ascii=False, indent=2))
                return 0 if receipt["complete"] else 1
            print(json.dumps(summarize(f), ensure_ascii=False, indent=2))
        return 0
    if args.fixed_alpha:
        args.fixed_control = "alpha"
    if args.tile_resolve and (not args.two_sample or args.render_graph not in ("mixed", "strict")):
        parser.error("--tile-resolve requires --two-sample and --render-graph mixed or strict")
    if (args.keep_projection or args.fixed_control in PROJECTION_CONTROLS) and args.render_graph not in ("mixed", "strict"):
        parser.error("projection needs --render-graph mixed or strict")
    if args.graph_reuse and args.render_graph not in ("mixed", "strict"):
        parser.error("--graph-reuse requires --render-graph mixed or strict")
    if args.render_readback and args.fixed_control in ("exposure", "output"):
        parser.error("--render-readback disables the post pair required by this fixed control")
    if args.fixed_control in ("graph", "clear") and args.render_graph not in ("mixed", "strict"):
        parser.error("graph and clear controls require --render-graph mixed or strict")
    if args.fixed_window and not (args.fixed_rays or args.fixed_control):
        parser.error("select --fixed-rays or --fixed-control")
    if args.fixed_rays or args.fixed_control:
        args.fixed_window = args.fixed_window or [WINDOW_START + 15, 30, 24, 4]
        offset, stride, count, groups = args.fixed_window
        if not (0 < offset and 0 < stride <= WINDOW_END and 1 <= count <= 720 and 1 <= groups <= 16
                and offset + stride * (count - 1) < WINDOW_END):
            parser.error("invalid fixed window or outside first battle")
        if args.sub_merge or args.encode_thread == 0 or args.window:
            parser.error("fixed replay needs the dedicated recorder, no merging and no window")
    msaa_fixed = (args.two_sample and args.fixed_control in ("alpha", "clear", *PROJECTION_CONTROLS, "depth", "depth-aa", "composite", "resolve", "shadow", *FIXED_POST_BYTES)
                  and args.render_graph in ("mixed", "strict") and not (args.ray_check or args.ray_compare))
    if args.fixed_control in ("composite", "resolve", "shadow") and not msaa_fixed:
        parser.error(f"{args.fixed_control} replay needs --two-sample and --render-graph mixed or strict")
    if (args.ray_check or args.ray_compare or args.fixed_window) and (args.frame_graph is not None or args.gpu_every or
                                               args.trace_texture_usage or not (args.single_sample or msaa_fixed)):
        parser.error("fixed and ray trials need exclusive profiling and --single-sample except for graph alpha, clear, projection, depth, composite, resolve, shadow, and post trials with --two-sample")
    if args.graph_slot_pressure and (not args.frame_generation
                                      or not 3 < args.graph_slot_pressure[0] < 2**32-3
                                      or not 1 <= args.graph_slot_pressure[1] <= 3):
        parser.error("--graph-slot-pressure needs publication capture, PICTURE and 1–3 publications")
    if args.graph_main_stall and (not args.frame_generation or args.fps_limit >= 60 or args.graph_defer_picture
                                  or not 1 < args.graph_main_stall[0] < 2**32 or not 200 <= args.graph_main_stall[1] <= 800):
        parser.error("--graph-main-stall needs paired presentation, PICTURE and 200–800 ms, without deferral")
    if args.graph_delay_reset and (not args.graph_switch_height or args.fps_limit >= 60):
        parser.error("--graph-delay-reset needs scene switching and paired presentation")
    if args.graph_defer_picture is not None and (not args.frame_generation or not 1 < args.graph_defer_picture < 2**32):
        parser.error("--graph-defer-picture requires frame generation and a positive picture after startup")
    if args.graph_defer_count and (not args.graph_defer_picture or
                                   (args.graph_defer_count > 1 and args.fps_limit >= 60)):
        parser.error("--graph-defer-count needs --graph-defer-picture and paired presentation for multiple requests")
    if args.graph_switch_height and (not args.frame_generation or args.graph_upscale != "temporal" or
                                     args.graph_height not in (432, 540, 720) or
                                     args.graph_height == args.graph_switch_height):
        parser.error("--graph-switch-height needs temporal frame generation and a different 432/540/720 --graph-height")
    if args.frame_generation and (not args.graph_upscale or args.fps_limit not in (24, 30, 40, 48, 60)):
        parser.error("--frame-generation needs --graph-upscale and a 24/30/40/48/60 FPS source")
    if args.graph_upscale and (not args.window or args.render_graph not in ("mixed", "strict") or
                               args.frame_graph != "battle" or not args.credits_movie):
        parser.error("--graph-upscale needs --window --render-graph mixed/strict --frame-graph battle --credits-movie")
    if args.graph_height and (args.frame_graph != "battle" or not args.credits_movie):
        parser.error("--graph-height needs --frame-graph battle and --credits-movie")
    if args.frame_graph is not None and ((args.frame_graph != "battle" and args.frame_graph < 2) or args.gpu_every or args.trace_texture_usage):
        parser.error("--frame-graph needs JOB >= 2 and exclusive access to GPU profiling")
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

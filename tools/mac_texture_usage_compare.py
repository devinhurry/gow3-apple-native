#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read native texture-usage experiment logs; never count callbacks as frames."""
import argparse
from itertools import pairwise
import json
from pathlib import Path
import re
from statistics import median

WORD = re.compile(r"^GNM done (\d+) words=(\d+) ok$")
PIXEL = re.compile(r"^Mac pixel check at (\d+): (\d+) different, (\d+) outputs, ([0-9.]+) FPS distinct")
GPU = re.compile(r"^Metal 4 replay at (\d+) \(60 outputs\): GPU ([0-9.]+) ms")
DRAW = re.compile(r"^Metal 4 geometry ([0-9.]+) draws,")
WINDOW = re.compile(r"^G3 texuse window visible=([01]) display=(\d+) refresh_hz=([.\d]+)")

def read(root, number):
    p = root / f"battle{number}"
    d = json.loads((p / "summary.json").read_text())
    frames = set(d["pixel_check"]["full_window_frames"])
    rows, word, window = {f: {} for f in frames}, {}, None
    last = None
    with (p / "play.log").open(errors="replace") as f:
        for line in f:
            if m := WINDOW.match(line):
                window = bool(int(m[1])), int(m[2]), float(m[3])
            elif m := WORD.match(line):
                word[int(m[1])] = int(m[2])
            elif m := GPU.match(line):
                last = int(m[1])
                if last in rows: rows[last]["gpu"] = float(m[2])
            elif last in rows and (m := DRAW.match(line)):
                if "draws" in rows[last]: raise ValueError(f"extra draw report: {number}/{last}")
                rows[last]["draws"] = float(m[1])
            elif (m := PIXEL.match(line)) and int(m[1]) in rows:
                rows[int(m[1])]["distinct"] = float(m[4])
    for frame, row in rows.items():
        seq = tuple(word.get(i) for i in range(frame-59,frame+1))
        if None not in seq:
            row["words_vector"] = seq
            row["words_total"] = sum(seq)
    d["number"],d["rows"],d["native_window"] = number, rows, window
    return d

def describe(d):
    img, gpu, display = d["pixel_check"], d["replay"], d["display"] or {}
    rows = d["rows"]
    return {
        "run": d["number"], "binary": d["binary_sha256"], "mode": d["texture_usage_actual"],
        "selection": d["texture_usage_stats"]["selection"], "counters": d["texture_usage_stats"]["counters"],
        "selection_ok": d["texture_usage_ok"], "single_sample": d["single_sample"],
        "diagnostic": d["diagnostic"], "native_window_visible_id_hz": d["native_window"],
        "complete": d["measurement_complete"], "run_ok": d["run_ok"], "exit": d["process_exit_code"],
        "failures": d["failures_entire_log"], "anchor": d["anchor"], "input_skips": len(d["inputs_skipped"]),
        "historical_inputs": d["reference_inputs_within_tolerance"],
        "actual_discrete": [img["different_outputs"],img["outputs_compared"]],
        "render": img["different_outputs_per_second"], "gpu_ms": gpu["gpu_feedback_ms_per_output"],
        "worst_60": min(r["distinct"] for r in rows.values() if "distinct" in r),
        "mean_draws": gpu["draws_per_output"],
        "present_hz": display.get("presented_per_second"), "present_confirmed": display.get("confirmed"),
    }

def overlap(a,b,tolerance=.02):
    pairs=[]
    drift=b["anchor"]-a["anchor"]
    aes, bes = a["rows"], b["rows"]
    for f,x in aes.items():
        y = bes.get(f+drift)  # no pairing of mismatched scene offsets
        if not y or not all("words_total" in k and "draws" in k for k in (x,y)):
            continue
        draws=y["draws"]/max(x["draws"],1)-1
        words=y["words_total"]/max(x["words_total"],1)-1
        if abs(draws)<=tolerance and abs(words)<=tolerance:
            pairs.append({
                "frames":[f,f+drift], "equal_pm4_word_sizes_only": x["words_vector"]==y["words_vector"],
                "draw_delta":draws, "word_delta":words,
                "gpu_delta_ms":y["gpu"]-x["gpu"], "pixel_rate_delta":y["distinct"]-x["distinct"],
            })
    return {"runs":[a["number"],b["number"]],"mode":[a["texture_usage_actual"],b["texture_usage_actual"]],
            "same_binary":a["binary_sha256"]==b["binary_sha256"],"anchor_difference":drift,
            "threshold":tolerance,"near_size_and_draw_windows":pairs,
            "near_median_gpu_delta_ms":median(r["gpu_delta_ms"] for r in pairs) if pairs else None,
            "note":"identical PM4 command lengths and draw counts alone do not prove workload or content equality"}

def aggregate(group):
    groups={}
    for d in group:
        key=(d["texture_usage_actual"],d["single_sample"])
        if d["texture_usage_ok"] and d["measurement_complete"] and d["process_exit_code"]==0 and not d["failures_entire_log"] and not d["diagnostic"]:
            groups.setdefault(key,[]).append(d)
    out={}
    for (mode,single),runs in groups.items():
        p=[d["pixel_check"] for d in runs]
        count=sum(x["different_outputs"] for x in p)
        t=sum(x["different_outputs"]/x["different_outputs_per_second"] for x in p if x["different_outputs_per_second"])
        out[f"{mode}:{'1x' if single else 'default2x'}"]={"runs":[d["number"] for d in runs],
            "accepted_render_only":count/t if t else None,
            "gpu_ms_median":median(d["replay"]["gpu_feedback_ms_per_output"] for d in runs),
            "draws_median":median(d["replay"]["draws_per_output"] for d in runs)}
    return out

def main():
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--root",type=Path,required=True)
    cli.add_argument("runs",type=int,nargs="+")
    args=cli.parse_args()
    data=[read(args.root,n) for n in args.runs]
    print(json.dumps({
        "runs":[describe(d) for d in data],
        "adjacent_matches":[overlap(a,b) for a,b in pairwise(data)],
        "per_mode_render_only":aggregate(data),
    },ensure_ascii=False,indent=2))

if __name__=="__main__":
    main()

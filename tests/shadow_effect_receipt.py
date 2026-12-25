# SPDX-License-Identifier: GPL-2.0-or-later
"""Parse bounded attachment metadata. Never certify coverage or render parity."""
from __future__ import annotations


def inspect(lines):
    rows = []
    truncated = False
    for line in lines:
        if not line.startswith("feet-effect "):
            continue
        try:
            parts = [x.split("=", 1) for x in line.strip().split()[1:]]
            fields = dict(parts)
        except ValueError:
            return "unknown"
        if len(fields)!=len(parts):
            return "unknown"
        if fields.get("truncated") == "1":
            truncated = True
            continue
        if "id" not in fields or "kind" not in fields:
            return "unknown"
        rows.append(fields)
    if truncated or not rows:
        return "unknown"
    try:
        ids = [int(r["id"]) for r in rows]
        if ids != list(range(1, len(rows)+1)):
            return "unknown"
        bindings = [r for r in rows if r["kind"]=="binding"]
        if len(bindings)!=1:
            return "unknown"
        b = bindings[0]
        rid = int(b["resolve_event"])
        if not 0<rid<int(b["id"]) or b.get("typed")!="1" or b.get("map_known")!="1":
            return "unknown"
        r = rows[rid-1]
        if r["kind"]!="resolve" or r["frame"]!=b["frame"]:
            return "rejected"
        if (int(r["order"])>=int(b["order"]) or r["generation"]!=b["generation"] or
            r["last_submit"]!=b["last_submit"]):
            return "rejected"
        for row in rows[rid:int(b["id"])-1]:
            if row["kind"] in {"bookkeeping", "resolve"}:
                # Submission serials can be equal for distinct events.
                # A later bookkeeping effect or resolve prevents a clean join.
                return "rejected"
        # A typed bound resolve does not account for all previous writers.
        return "typed-resolve-bound-only"
    except (KeyError, ValueError):
        return "unknown"

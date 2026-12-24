# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline ordered coverage contract; does not ingest old visibility logs."""
from __future__ import annotations
from dataclasses import dataclass

@dataclass(frozen=True)
class View:
    resource: int
    parent: int
    mapping: int
    content: int
    write: int
    samples: int
    texture_type: str
    format: str

@dataclass(frozen=True)
class Packet:
    identity: tuple[int, int, int]
    target_generation: tuple[int, int]
    view: View | None
    baseline_equal: bool | None
    readonly_depth_owner: bool | None
    # C: proved untouched; W: full overwrite; U: uncertain effect.
    effects: bytes | None

def reduce_roi(roster, receipts, sample_count, expected_view, target_generation, *, complete, truncated):
    """Per-sample result: 1 verified; 0 known no witness; ? unknown.

    The roster must contain all possible same-target writers in actual order,
    including other programs, clears and transfers. Resolve lineage is not
    inferred. An incomplete/truncated roster cannot establish coverage.
    """
    if (not roster or sample_count < 1 or len(set(roster)) != len(roster) or
        list(roster) != sorted(roster) or len({k[0] for k in roster}) != 1 or
        set(receipts)-set(roster)):
        raise ValueError("invalid same-frame roster")
    if not complete or truncated:
        return b"?"*sample_count
    result=bytearray(b"0"*sample_count)
    for identity in roster:
        p=receipts.get(identity)
        if p is not None and p.identity!=identity:
            raise ValueError("packet identity mismatch")
        if p is None or p.effects is None or p.target_generation!=target_generation:
            result[:]=b"?"*sample_count
            continue
        if len(p.effects)!=sample_count:
            raise ValueError("ROI layout mismatch")
        for i, e in enumerate(p.effects):
            if e==ord("C"):
                continue
            if e==ord("U"):
                result[i]=ord("?")
            elif e==ord("W"):
                if p.view is None or p.baseline_equal is None or p.readonly_depth_owner is None:
                    result[i]=ord("?")
                else:
                    ok=(p.view==expected_view and p.baseline_equal and p.readonly_depth_owner)
                    result[i]=ord("1" if ok else "0")
            else:
                raise ValueError("unrecognized effect")
    return bytes(result)

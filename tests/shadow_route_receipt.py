# SPDX-License-Identifier: GPL-2.0-or-later
"""Analyze retained receipts without inferring presence from shader fetches."""
import re

FRAME = re.compile(r"^feet-scout frame=(\d+) closed=1 roster_complete=0 ")
VS = "3af97853d381d0b6"

def summarize(lines, battle_anchor, reference_anchor=3102, reference_output=3920):
    if battle_anchor is None or not 0 <= battle_anchor <= 0xFFFFFFFF:
        raise ValueError("missing validated battle trigger")
    qualified=0
    fetches=0
    output_at=None
    for ln in lines:
        if ln.startswith(f"Metal 4 fetch {VS}_0 "):
            fetches+=1
        if ln.startswith("feet-anchor ") and "cohort=historical-packet-shape-only" in ln:
            qualified+=1
        m=FRAME.match(ln)
        if m:
            if output_at is not None: raise ValueError("ambiguous frame close")
            output_at=int(m[1])
    return dict(qualified=qualified,fetches=fetches,observed_output=output_at,
                observed_offset=None if output_at is None else output_at-battle_anchor,
                comparable_reference_offset=reference_output-reference_anchor,
                suggested_inspection_only=battle_anchor+reference_output-reference_anchor)

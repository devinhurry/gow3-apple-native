"""Read an already saved real-guest Mini observation. Never infer iPhone FPS."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

PROBE = re.compile(r"^VideoOut guest-eop job=(\d+) accepted=(\d+) slot=(-?\d+) writerSlot=(\d+) "
                   r"storage=(\d+) write=(\d+) directMatch=([01])(?: retired=(\d+) open=(\d+))?$")
# Guest scanout and both profile markers are on the single serial VideoOut thread.
# Do not count approximate frame starts inferred from GNM flip submissions.
MARKER = re.compile(r"^Metal 4 scanout at (\d+):")

def summarize(run):
    summary=json.loads((run/"summary.json").read_text())
    if not summary["run_ok"] or not summary["measurement_complete"] or not summary["raw_720"]["complete"]:
        raise ValueError("Incomplete gameplay evidence")
    frames=summary["raw_720"]["frames"]
    lo,hi=frames[0]-59,frames[-1]
    probes=[]
    aligned=set()
    for line in (run/"play.log").read_text(errors="replace").splitlines():
        if m:=PROBE.fullmatch(line):
            probes.append([int(x) if x is not None else None for x in m.groups()])
        if m:=MARKER.match(line):
            n=int(m.group(1))
            if n!=len(probes): raise ValueError("Kernel scanout count does not align with probe lines")
            aligned.add(n)
    if not set(frames)<=aligned: raise ValueError("Missing serial scanout anchors")
    if len(probes)<hi: raise ValueError("Not enough observed scanouts")
    def quantify(rows):
        counts=Counter()
        for job,prefix,s,ws,g,v,ok,retired,active in rows:
            counts["total"]+=1
            if not job: counts["no_unique_eop"]+=1
            if not ok: continue
            assert job and job<=prefix and s==ws and g and v
            counts["direct_match"]+=1
            counts["equal_job_prefix" if job==prefix else "later_admitted"]+=1
            if retired is None: continue
            if retired>=prefix: counts["request_prefix_retired"]+=1
            if active: counts["worker_active"]+=1
            if retired>=prefix and not active: counts["retired_idle_snapshot"]+=1
            if retired==job==prefix and not active: counts["same_job_retired_idle_snapshot"]+=1
        return counts
    return dict(anchor=summary["anchor"],window=[lo,hi],all=quantify(probes),
                battle=quantify(probes[lo-1:hi]),physical_read_leases=0,device="Mini",
                note="Scanout ordinals on the reference path; samples are observations, not atomic read leases.")
if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run",type=Path)
    print(json.dumps(summarize(parser.parse_args().run),indent=2))

"""Promote only the latest real isolated gameplay preview after operator review.

This does not issue game controls, claim image understanding, or certify sample ROI.
"""
import argparse
import os
from pathlib import Path
import re
import tempfile

STAGE=Path("/Volumes/Example/GOW3/_wide-air-recovery")
PREVIEW=re.compile(r"^AIR_GAIA_PREVIEW id=(\d+) frame=(\d+) diagnostic_only=1$",re.M)
CHECKPOINT="AIR_GAIA_CHECKPOINT source=existing-exact-inode positive_read_bytes=278528 complete=1"

def atomic_new(path,data):
    fd,temp=tempfile.mkstemp(prefix=".gaia-bench-world-",dir=path.parent)
    try:
        with os.fdopen(fd,"w",encoding="ascii") as f:
            f.write(data)
        os.link(temp,path)
    finally:
        os.unlink(temp)

ARMED=re.compile(r"^gaia-shadow-bench armed=1 points=[0-9:,]+ roi_verified=0$",re.M)


def issue(out, preview):
    if out.resolve()!=out or out.parent!=STAGE or not out.name.startswith("capture43-gaia-headless-shadow-bench-"):
        raise ValueError("not an isolated Gaia shadow bench")
    if (out/"receipt.json").exists() or not (out/"headless-control-ready.json").is_file():
        raise ValueError("not a live qualified QA directory")
    text=(out/"play.log").read_text(errors="replace")
    load=text.find(CHECKPOINT)
    if load<0 or not ARMED.search(text):
        raise ValueError("actual bench arm and full stock Load required")
    previews=list(PREVIEW.finditer(text))
    if not previews or previews[-1].start()<load or int(previews[-1][1])!=preview:
        raise ValueError("visually inspect the latest actual post-Load preview")
    if not (out/f"gaia-observe-{preview:02}.png").is_file():
        raise ValueError("missing exact preview image")
    if "gaia-bench-world visual_operator=1" in text:
        raise ValueError("one world promotion per isolated run")
    atomic_new(out/"gaia-bench-world.request",f"{preview} {int(previews[-1][2])} world-not-omega\n")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("out",type=Path)
    p.add_argument("--visually-confirmed-world-not-omega-preview",required=True,type=int)
    a=p.parse_args()
    issue(a.out,a.visually_confirmed_world_not_omega_preview)

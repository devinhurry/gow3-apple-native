"""One short offscreen 1680 allocation+first PM4 metadata acceptance only."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import time

from air_fit43_run import GRAPHICS,PAIR,ROM_INDEX
from air_gaia_checkpoint import SOURCE,STAGE,stage
from air_wide_probe_link import sha

HOST="d4dee2bef5a257f73635eaa48be03d48475fdaa2963c1800478682d8db7485c0"
FIRST_RECT_HOST="pending-offline-seal"
BOOT="162965332c28f16030641cc10382b96329b9fcf803f56e2d05d67f6cb7764ef1"
PATCH="8d2fd5358e9fbcec1b899f3277f1227eef20e8f3d1514619ded27fd55ca32045"
CONTENT="60fafb7ce3c56e0d209ad77657f42ace2c2159e06521ae23aa35cfff2de4fb3d"
TARGETS="iOS VideoOut: 3 render targets 1680x720, pitch 1792, format 0x80000000, tiling 0"

def classify(text):
    reports=re.findall(r"^AIR_1680_METADATA_DONE status=(-?\d+) draw=(\d+) flip=(\d+) targets=(\d+) terminal=(.*)$",text,re.M)
    actual=re.findall(r"^air-1680 (draw|dispatch|eop) .+$",text,re.M)
    target_ok=text.splitlines().count(TARGETS)==1
    if len(reports)!=1:return False,actual,"missing or ambiguous terminal",target_ok
    _,draw,flip,targets,terminal=reports[0]
    if not terminal:
        worker=re.findall(r"^GNM worker stopped: (Air 1680 [^\n]+)$",text,re.M)
        if len(worker)==1:terminal=worker[0]
    success=(draw==flip=="0" and targets=="3" and target_ok and len(actual)==1 and
             re.search(r"first stock (draw|dispatch); no dispatch|EOP boundary; no write or ack",terminal) is not None)
    return success,actual,terminal,target_ok

def classify_rect(text):
    lines=text.splitlines()
    reports=re.findall(r"^AIR_1680_METADATA_DONE status=(-?\d+) draw=(\d+) flip=(\d+) targets=(\d+) terminal=(.*)$",text,re.M)
    if len(reports)!=1:return False,"missing or ambiguous terminal"
    _,draw,flip,targets,terminal=reports[0]
    worker=re.findall(r"^GNM worker stopped: (Air 1680 [^\n]+)$",text,re.M)
    if not terminal and len(worker)==1:terminal=worker[0]
    sentinel=("AIR_1680_SENTINEL before=1209600 after_zero=1209600 unchanged=0 other=0 "
              "queued=1 drained=1 load=1 store=1")
    success=(terminal=="Air 1680 exact first stock rectangle drained; no EOP or flip" and
        draw=="1" and flip=="0" and targets=="3" and lines.count(TARGETS)==1 and lines.count(sentinel)==1 and
        len(re.findall(r"^air-1680 stock-fragment bytes=16 verified_slot=0 generation=[1-9][0-9]*$",text,re.M))==1 and
        len(re.findall(r"^air-1680 draw ",text,re.M))==1 and
        not re.search(r"^air-1680 (eop|dispatch) ",text,re.M))
    return success,terminal

def run(a):
    first_rect=a.authorize_first_rect
    if not (a.authorize!=first_rect) or a.out.parent.resolve()!=STAGE or not a.out.name.startswith("wide1680-stock-pm4-"):
        raise ValueError("explicit short 1680 metadata authorization required")
    seal=json.loads((a.link/"link.json").read_text())
    binary=a.link/"metadata1680"
    host=FIRST_RECT_HOST if first_rect else HOST
    if (seal["host"]!=host or sha(binary)!=host or seal["profile"]!=1680 or len(seal["aot"])!=37 or
        not seal.get("typed_dual") or bool(seal.get("first_stock_rect"))!=first_rect or
        seal["game_run"] or seal["actual_draw"] or seal["actual_flip"] or seal["actual_ack"] or
        sha(a.native/"boot-linked.bin")!=BOOT or sha(a.native/"patches.bin")!=PATCH or
        sha(a.native/"content.bin")!=CONTENT):
        raise ValueError("unqualified 1680 source")
    if first_rect:subprocess.run(["/usr/bin/codesign","--verify","--strict",binary],check=True)
    pair=a.bundle/"Pair.plist"
    if sha(a.graphics)!=GRAPHICS or sha(pair)!=PAIR or shutil.disk_usage("/").free<20*2**30:
        raise ValueError("unqualified original assets or insufficient Air root disk headroom")
    with a.rom.open("rb") as f:
        magic,off,count,n=struct.unpack("<8sQQQ",f.read(32))
        if magic!=b"DMROMFS1" or count>8<<20 or n!=3928 or off+count!=a.rom.stat().st_size:
            raise ValueError("unqualified ROM index")
        f.seek(off)
        if hashlib.sha256(f.read(count)).hexdigest()!=ROM_INDEX:raise ValueError("ROM index mismatch")
    # Identical clean local save staging as Gaia session. This observer
    # deliberately never attempts menu, input or claims loading the save.
    stage(SOURCE,a.out)
    home=a.out/"home";tmp=a.out/"tmp";user=a.out/"User"
    home.mkdir(mode=0o700);tmp.mkdir(mode=0o700)
    env=dict(PATH="/usr/bin:/bin",HOME=str(home),CFFIXED_USER_HOME=str(home),TMPDIR=str(tmp),
        GOW3_GPU_USER_DIR=str(user),G3_AIR_WIDE_1680_METADATA=
            "exclusive-first-original-rect-no-ack" if first_rect else "read-only-first-stock-packet",
        G3_BENCH_NO_AUTO_CAPTURE="1",G3_PSO_ARCHIVE="0",G3_PSO_MANIFEST="0",DM_NVN_PROF="0")
    start=time.monotonic()
    with (a.out/"play.log").open("w") as log:
        try:status=subprocess.run([binary,a.rom,a.graphics,pair,a.native,user],env=env,cwd=a.out,
                 stdin=subprocess.DEVNULL,stdout=log,stderr=subprocess.STDOUT,timeout=30).returncode
        except subprocess.TimeoutExpired:status="timeout"
    text=(a.out/"play.log").read_text(errors="replace")
    actual,textual,terminal,targets=classify(text)
    if first_rect:actual,terminal=classify_rect(text)
    if any(a.out.glob("*.png")):raise ValueError("unexpected image in isolated first-packet mode")
    receipt=dict(host=host,elapsed=round(time.monotonic()-start,3),exit=status,
        qualified=actual,packet_types=textual,terminal=terminal,targets=targets,
        verified_first_stock_rect=first_rect and actual,
        no_draw_authorized=not first_rect,no_flip_authorized=True,no_ack_authorized=True,loaded_scene=False)
    (a.out/"receipt.json").write_text(json.dumps(receipt,indent=2)+"\n")
    return 0 if actual else 5

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--authorize-first-pm4",dest="authorize",action="store_true")
    p.add_argument("--authorize-first-rect",action="store_true")
    for n in ("link","native","bundle","rom","graphics","out"):p.add_argument("--"+n,type=Path,required=True)
    raise SystemExit(run(p.parse_args()))

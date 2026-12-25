"""Local-only, no-launch reconstruction of the checked CUSA01740 wide inputs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

import internal_profile_preflight as p

BASE_PIN="cfe06e28a5822282b2e4b69d1cffc76fde5232339b08fcfcf5965e313b88bbfa"
WIDE_1560_PIN="2bcf375dc6f81f3a1ce23a28968dff936512705ae0d7f6c1bbda5d9c86fc8e5a"
CAMERA={0x1cbeef:1,0x1cbc59:0,0x1cc979:0,0x1cc0df:0}
LITERAL=0x1f0b47

def sha(data):
    return hashlib.sha256(data).hexdigest()

def geometry(width,height):
    if height==720 and width in (1440,1560,1680):
        return "hor-plus",width/1280
    if (width,height)==(1280,960):
        # Stock camera builds reciprocals of f and f/aspect. Keep f untouched
        # for Vert+: X is invariant, Y changes with the actual new aspect.
        return "vert-plus",1.0
    raise ValueError("unreviewed native aspect geometry")

def wide_inputs(width,game,base,out,height=720):
    geometry(width,height)
    if p.game_title_id(game)!="CUSA01740":
        raise ValueError("unreviewed title or geometry")
    _,xml,ver,_=p.game_profile_for(game)
    elf=p.module(game/'eboot.bin')['elf']
    segs,original=p.eboot_segments(elf),p.eboot_image(elf)
    boot=(base/'boot-linked.bin').read_bytes()
    if sha(boot)!=BASE_PIN: raise ValueError("unsealed baseline")
    _,im=p.read_boot_linked(boot)
    offset=len(boot)-len(im)
    reverted=bytearray(boot)
    for at,data in p.compile_patches(xml,[p.INTRO,p.BASE],ver,segs,original):
        if boot[offset+at:offset+at+len(data)]!=data:raise ValueError("wrong baseline patch")
        reverted[offset+at:offset+at+len(data)]=original[at:at+len(data)]
    if original[LITERAL:LITERAL+8]!=struct.pack("<ff",16/9,16/9):
        raise ValueError("original aspect pair mismatch")
    p.MAP={3840:width,2160:height,1920:width//2,1080:height//2}
    p.derive(xml).write(out/'checked.xml')
    delta=p.compile_patches(out/'checked.xml',[p.INTRO,p.CANDIDATE],ver,segs,original)
    if len(delta)!=17: raise ValueError("unexpected stock write count")
    delta.append((LITERAL,struct.pack("<ff",width/height,width/height)))
    _,candidate=p.apply_file_writes(elf,bytes(reverted),delta,p.read_boot_linked)
    if width==1560 and sha(candidate)!=WIDE_1560_PIN:
        raise ValueError("candidate does not reproduce previously sealed exact 1560 boot")
    (out/'boot-linked.bin').write_bytes(candidate);p.write_patches(out,delta)
    shutil.copyfile(base/'content.bin',out/'content.bin')
    return candidate

def generate(boot,width,base,recompiler,out,height=720):
    mode,focal_scale=geometry(width,height)
    build=out/'aot'
    build.mkdir()
    spans,image=p.read_boot_linked(boot)
    entry=struct.unpack_from("<Q",boot,16)[0]
    header=struct.pack("<16sHHIQQQIHHHHHH",b"\x7fELF\x02\x01\x01".ljust(16,b"\0"),
                       3,62,1,entry,64,0,0,64,56,len(spans),0,0,0)
    programs=b"".join(struct.pack("<II6Q",1,flags,16384+at,at,0,n,n,16384) for at,n,flags in spans)
    linked=build/'linked.elf';linked.write_bytes((header+programs).ljust(16384,b"\0")+image)
    for name in ('functions.tsv','offsets.txt'):shutil.copyfile(base/'aot'/name,build/name)
    env=os.environ|{'BB_JIT':'0','BB_RECOMP_TRACE':'1','GOW3_AOT_INCLUDE_STUBS':'1','GOW3_AOT_GUARDED_TABLES':'1'}
    with (out/'aot.log').open('w') as log:
        subprocess.run([str(recompiler),str(linked),str(build/'functions.tsv'),str(build/'recomp.c'),
                        '@'+str(build/'offsets.txt')],env=env,stdout=log,stderr=subprocess.STDOUT,check=True)
    sites={}
    def adjust(m):
        at=int(m[1],16);line=m[2]
        if at not in CAMERA:return line
        i=CAMERA[at]
        if f'rc_vset(&c->v[{i}]' not in line or 'rc->step' in line or 'rc->bail' in line:
            raise ValueError(f"wrong traced camera operation at {at:#x}")
        if at in sites: raise ValueError("duplicate camera instruction boundary")
        sites[at]=True
        if mode=="vert-plus":return line
        return line+f' c->v[{i}].f[0] *= {focal_scale:.8g}f; /* CUSA01740 Hor+ */'
    from aot_vector_cache import transform
    pins={}
    for path in sorted(build.glob('recomp*.c')):
        raw=path.read_text()
        x=re.sub(r'rc->trace\(0x([0-9a-f]+), r, c\); ([^\n]*)',adjust,raw)
        x=x.replace('    unsigned poll_spins = 0;\n','')
        x=re.sub(r' \{ rc_poll_wait\(&poll_spins\); goto (L_[0-9a-f]+); \} else \{ poll_spins = 0; \}',r' goto \1;',x)
        if 'rc->trace(' in x or 'poll_spins' in x:raise ValueError("unknown trace normalization")
        x,_=transform(x);path.write_text(x);pins[path.name]=sha(x.encode())
    if len(pins)!=37 or set(sites)!=set(CAMERA):raise ValueError(f"incomplete codegen: {len(pins)} files, {list(map(hex,sites))}")
    return pins

def main():
    a=argparse.ArgumentParser(description=__doc__)
    for x in ('game','baseline','out'):a.add_argument('--'+x,type=Path,required=True)
    a.add_argument('--width',type=int,choices=(1280,1440,1560,1680),required=True)
    a.add_argument('--height',type=int,choices=(720,960),default=720)
    a.add_argument('--recompiler',type=Path)
    v=a.parse_args();mode,focal_scale=geometry(v.width,v.height);v.out.mkdir(mode=0o700)
    data=wide_inputs(v.width,v.game,v.baseline,v.out,v.height)
    receipt={"width":v.width,"height":v.height,"projection_intent":mode,"focal_scale":focal_scale,
             "exact_prior_boot":v.width==1560,"boot_sha256":sha(data),
             "patch_sha256":sha((v.out/'patches.bin').read_bytes()),"game_run":False}
    (v.out/'boot-receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
    if v.recompiler:receipt["aot_source_pins"]=generate(data,v.width,v.baseline,v.recompiler,v.out,v.height)
    (v.out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
if __name__=='__main__':main()

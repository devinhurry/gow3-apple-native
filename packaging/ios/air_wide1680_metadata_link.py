"""Offline incremental link: genuine stock 1680 allocation + one PM4 observer."""

import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess

from air_wide_probe_link import sha
from native import REPO

FIXTURE_HOST="4aee6b3898abbb55bdb1acc70b170944c3158033af170f6abf19fe729f2e3695"
OBS_HOST="7c49646c7cdfb9b96d0a0541eeacaad4bde74c0e385cb51a3ec795ebe49ba777"
REGISTER_HOST="4f58e60497ee1b52e91ad87bbd96d0f6e5ae706d0f5ca53ae2002aabcb72f534"

def load(path):
    return json.loads((path/"link.json").read_text())

def link(stock,registration,observer,out,typed_dual=False,first_stock_rect=False):
    if first_stock_rect and not typed_dual:raise ValueError("first rect requires typed metadata")
    stock_seal=load(stock)
    reg=load(registration)
    obs=load(observer)
    if (stock_seal.get("host"),sha(stock/"capture43"),obs.get("host"),sha(observer/"registration"),
        reg.get("binary_sha256"),sha(registration/"registration"))!=(
            FIXTURE_HOST,FIXTURE_HOST,OBS_HOST,OBS_HOST,REGISTER_HOST,REGISTER_HOST):
        raise ValueError("mismatched renderer, registration or metadata donor")
    if (not stock_seal["wide1680_fixture"] or not stock_seal["no_audio_device"] or
        reg["profile"]!=1680 or reg["renderer_linked"] or len(reg["aot"])!=37):
        raise ValueError("wrong donor kind")
    old=shlex.split((stock/"commands.txt").read_text().splitlines()[-1])
    native=shlex.split((registration/"commands.txt").read_text().splitlines()[-1])
    metadata_cmd=shlex.split((observer/"commands.txt").read_text().splitlines()[-1])
    native_aot={Path(n).name:Path(n) for n in native if Path(n).name in reg["aot"]}
    if len(native_aot)!=37 or any(sha(p)!=reg["aot"][name] for name,p in native_aot.items()):
        raise ValueError("unsealed native AOT cohort")
    scoped={"Bootstrap.c.o":observer/"Bootstrap.c.o","Submit.c.o":observer/"Submit.c.o",
            "runtime_memory.c.o":registration/"runtime_memory.c.o"}
    if not all(str(p) in (native if n=="runtime_memory.c.o" else metadata_cmd)
               for n,p in scoped.items()):
        raise ValueError("unproven native callback input")

    out.mkdir(mode=0o700)
    (out/"tmp").mkdir(mode=0o700)
    (out/"tests").mkdir()
    (out/"src").symlink_to(stock/"src")
    source=(stock/"tests/ios_play.m").read_text()
    gate='getenv("G3_AIR_1680_FIXED_TARGET_FIXTURE")'
    value='"exclusive-resource-allocation-no-guest"'
    start='        const BOOL allocated=[screen airWide1680AllocationProof];'
    end='        return allocated ? 0 : 6;'
    for token in (gate,value,start,end,'#import "Screen.h"'):
        if source.count(token)!=1:raise ValueError("changed standalone fixture")
    source=source.replace('#import "Screen.h"','#import "Screen.h"\n@interface G3Screen (AirWide1680)\n- (G3Display)airWide1680MetadataDisplay;\n@end',1)
    source=source.replace(gate,'getenv("G3_AIR_WIDE_1680_METADATA")',1).replace(value,'"read-only-first-stock-packet"',1)
    dialog=source.index("void g3_show_dialog(")
    dialog_end=source.index("static unsigned frames, stopAfter, lastVisible;",dialog)
    source=source[:dialog]+'''void g3_show_dialog(const char *title,const char *text,const char *const *items,unsigned count,int focus) {
    (void)title;(void)text;(void)items;(void)count;(void)focus;
    gow3_ios_post_stop("Unexpected dialog in Air 1680 metadata host");
}

'''+source[dialog_end:]
    i=source.index(start)
    if not source.rstrip().endswith("    }\n}"):raise ValueError("changed fixture main ending")
    source=source[:i]+'''        G3Display d=[screen airWide1680MetadataDisplay];
        G3BootReport report={0};
        if (!d.context || !d.resize || !d.targets || d.drawGuest || d.flip ||
            d.release || d.dma || d.flush || d.query || d.preview || d.width!=1680 || d.height!=720)
            return 3;
        int result=gow3_ios_boot(argv[4],argv[1],argv[5],d,&report);
        fprintf(stderr,"AIR_1680_METADATA_DONE status=%d draw=%llu flip=%llu targets=%d terminal=%s\\n",
            result,(unsigned long long)report.draws,(unsigned long long)report.flips,report.buffers,report.error);
        fflush(NULL);
        _Exit(5); // Observer-only terminal; receipts, not exit code, convey observation.
    }
}
'''
    if first_stock_rect:
        source=source.replace('"read-only-first-stock-packet"','"exclusive-first-original-rect-no-ack"',1)
        source=source.replace("d.drawGuest || d.flip","!d.drawGuest || d.flip",1)
    (out/"tests/ios_play.m").write_text(source)

    lines=(stock/"commands.txt").read_text().splitlines()
    cmd=next(shlex.split(x) for x in lines if str(stock/"tests/ios_play.m") in shlex.split(x))
    cmd=[str(out/"tests/ios_play.m") if x==str(stock/"tests/ios_play.m")
         else str(out/"ios_play.m.o") if x==str(stock/"ios_play.m.o") else x for x in cmd]
    env=dict(os.environ,TMPDIR=str(out/"tmp"),CLANG_MODULE_CACHE_PATH=str(out/"tmp"/"modules"))
    def run(argv):
        with (out/"commands.txt").open("a") as f:f.write(shlex.join(argv)+"\n")
        subprocess.run(argv,check=True,env=env)
    run(cmd)
    if typed_dual:
        obs_lines=[shlex.split(line) for line in (observer/"commands.txt").read_text().splitlines()]
        submit=next(c for c in obs_lines if str(observer/"Submit.c.o")==c[-1])
        if "-DG3_AIR_WIDE_1680_METADATA=1" not in submit:raise ValueError("missing exact metadata mode")
        submit[-1]=str(out/"Submit.c.o")
        run(submit)
        scoped["Submit.c.o"]=out/"Submit.c.o"
    if first_stock_rect:
        original=REPO/"packaging/ios/Screen.m"
        current=original.read_text()
        target=out/"Screen.m"
        screen=(stock/"packaging/ios/Screen.m").read_text()
        feature="#if G3_AIR_WIDE_FIRST_RECT || G3_AIR_WIDE_1680_FIRST_DRAW"
        def splice(start,end):
            nonlocal screen
            if screen.count(end)!=1 or current.count(start)!=1 or end not in current:
                raise ValueError("changed stock renderer proof boundary")
            i=current.index(start);j=current.index(end,i)
            screen=screen.replace(end,current[i:j]+end,1)
        splice(feature+"\n    BOOL _airWideStrictLoad","    BOOL _commonColorLoad;")
        require_store="    pass.colorAttachments[0].storeAction = MTLStoreActionStore;\n"
        encode="    id<MTL4RenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];"
        mark=feature+"\n    if (_airWideStrictLoad"
        i,j=current.index(mark),current.index(encode,current.index(mark))
        depth="        pass.depthAttachment.storeAction = pass.stencilAttachment.storeAction = MTLStoreActionStore;\n    }\n"
        pattern=depth+require_store+encode
        if screen.count(pattern)!=1:raise ValueError("ambiguous stock post load/store boundary")
        screen=screen.replace(pattern,depth+require_store+current[i:j]+encode,1)
        section=feature+"\nstatic uint32_t airWideSentinelWord"
        end="#if G3_AIR_WIDE_FIRST_RECT\nstatic int airWideDrawOnly"
        proof=current[current.index(section):current.index(end)]
        adapter="#if TARGET_OS_OSX && G3_AIR_WIDE_1680_ADAPTER"
        next_method="- (BOOL)airWide1680AllocationProof"
        i,j=screen.index(adapter),screen.index(next_method,screen.index(adapter))
        screen=screen[:i]+proof+current[current.index(adapter):current.index(next_method)]+screen[j:]
        target.write_text(screen)
        c=next(shlex.split(x) for x in lines if str(stock/"packaging/ios/Screen.m") in shlex.split(x))
        c.insert(1,"-DG3_AIR_WIDE_1680_FIRST_DRAW=1")
        c[-3:]=[str(target),"-o",str(out/"Screen.m.o")]
        run(c)
        scoped["Screen.m.o"]=out/"Screen.m.o"
        for n in ("Bootstrap.c.o","Submit.c.o","runtime_memory.c.o"):
            src=registration if n=="runtime_memory.c.o" else observer
            cmds=[shlex.split(x) for x in (src/"commands.txt").read_text().splitlines()]
            c=next(c for c in cmds if c[-1]==str(src/n))
            c.insert(1,"-DG3_AIR_WIDE_1680_FIRST_DRAW=1")
            c[-1]=str(out/n)
            run(c)
            scoped[n]=out/n
    count=0
    for i,arg in enumerate(old):
        p=Path(arg)
        if p.suffix==".o":
            if sha(p)!=stock_seal["objects"][p.name]:raise ValueError("unsealed normal renderer input")
            if p.name in native_aot:
                old[i]=str(native_aot[p.name]);count+=1
            elif p.name in scoped: old[i]=str(scoped[p.name])
            elif p.name=="ios_play.m.o":old[i]=str(out/"ios_play.m.o")
        elif p==stock/"capture43":old[i]=str(out/"metadata1680")
        elif p==stock/"capture43.map":old[i]=str(out/"metadata1680.map")
    if count!=37:raise ValueError("not the entire 1680 output profile")
    run(old)
    executable=out/"metadata1680"
    nm=subprocess.check_output(["xcrun","nm","-u",executable],text=True,env=env)
    if any(x in nm for x in ("_NSApplication","_AudioQueue","_AudioDevice","_AudioUnit","_AudioOutput","_AVAudioEngine")):
        raise ValueError("unapproved UI/audio output provider")
    r=dict(host=sha(executable),stock=FIXTURE_HOST,metadata=OBS_HOST,registration=REGISTER_HOST,
           profile=1680,graphics=stock_seal["graphics"],boot=reg["boot"],patch=reg["patch"],
           aot=reg["aot"],runtime_override={k:sha(v) for k,v in scoped.items()},game_run=False,
           actual_draw=False,actual_flip=False,actual_ack=False,typed_dual=typed_dual,first_stock_rect=first_stock_rect)
    (out/"link.json").write_text(json.dumps(r,indent=2)+"\n")
    print(r["host"])

if __name__=="__main__":
    a=argparse.ArgumentParser(description=__doc__)
    for k in ("stock","registration","observer","out"):a.add_argument("--"+k,type=Path,required=True)
    a.add_argument("--typed-dual",action="store_true")
    a.add_argument("--first-stock-rect",action="store_true")
    v=a.parse_args()
    link(v.stock,v.registration,v.observer,v.out,v.typed_dual,v.first_stock_rect)

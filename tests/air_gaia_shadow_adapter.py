"""One-object external derivative for the exact, existing Gaia QA loader."""
from pathlib import Path
import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys

UNSIGNED = "3ad265cf3dcadcbb63ffcfb82791a0f80de15b7638b787c03bf782a3c7492c9a"


def sha(p):
    with p.open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()


def patched(s):
    old="    if (airCaptureFit43(image,rendered)) return;"
    relative="BOOL g3ShadowScoutRelative(void) { return shadowScoutRelative; }"
    assert s.count(old)==1 and s.count(relative)==1 and "static BOOL airGaiaHeadlessEnabled(void)" in s
    s=s.replace(relative, "static _Atomic bool shadowGaiaScope;\n"
                "BOOL g3ShadowScoutRelative(void) { return shadowScoutRelative || atomic_load(&shadowGaiaScope); }",1)
    return s.replace(old,'''    static unsigned shadowGaiaFirst;
    BOOL shadowGaiaSampling=NO;
    if(airGaiaHeadlessEnabled() && g3AirCheckpointPayloadRead()) {
        const BOOL staged=access("gaia-fit43-after-scene.request",F_OK)==0;
        if(!shadowGaiaFirst && rendered && staged) {
            shadowGaiaFirst=frames+1;
            atomic_store(&shadowGaiaScope,true);
            atomic_store(&shadowScoutCenter,frames+25);
            fprintf(stderr,"feet-window loaded_scene=gaia first=%u center=%u radius=24 historical_roi=0\\n",
                    shadowGaiaFirst,frames+25);
        }
        if(shadowGaiaFirst && frames<=shadowGaiaFirst+48) {
            atomic_store(&shadowScoutFrame,frames);
            shadowGaiaSampling=YES;
        } else if(shadowGaiaFirst && frames==shadowGaiaFirst+49) {
            atomic_store(&shadowScoutFrame,frames);
            fprintf(stderr,"feet-scout loaded_scene=gaia closed=1 coverage=unknown baseline=unknown\\n");
        }
    }
    if (!shadowGaiaSampling && airCaptureFit43(image,rendered)) return;''',1)


def build(donor,out,automatic=False,bench=False):
    seal=json.loads((donor/"link.json").read_text())
    assert seal["host"]==UNSIGNED==sha(donor/"capture43") and seal["no_audio_device"]
    assert seal["checkpoint_reader"] and seal["gaia_headless"] and not seal["game_run"]
    assert shutil.disk_usage("/").free>=20*2**30
    out.mkdir(mode=0o700)
    (out/"tmp").mkdir(mode=0o700)
    (out/"tests").mkdir()
    (out/"src").mkdir()
    (out/"src/runtime_pad_types.h").symlink_to(donor/"src/runtime_pad_types.h")
    source=out/"tests/ios_play.m"
    raw=(donor/"tests/ios_play.m").read_text()
    if automatic:
        from air_gaia_shadow_autosample import host,geometry
        source.write_text(host(raw))
    else:
        source.write_text(patched(raw))
    cmds=[shlex.split(line) for line in (donor/"commands.txt").read_text().splitlines()]
    compile_obj=cmds[1]; link=cmds[-1]
    old_obj=donor/"ios_play.m.o"
    assert compile_obj[-1]==str(old_obj) and link.count(str(old_obj))==1
    new_obj=out/old_obj.name
    compile_obj[compile_obj.index("-c")+1]=str(source)
    compile_obj[-1]=str(new_obj)
    env=dict(os.environ,TMPDIR=str(out/"tmp"),CLANG_MODULE_CACHE_PATH=str(out/"tmp"))
    subprocess.run(compile_obj,env=env,check=True)
    for arg in link:
        p=Path(arg)
        if p.suffix==".o":
            assert sha(p)==seal["objects"][p.name],p.name
    binary=out/"capture43"
    replacements={str(old_obj):str(new_obj)}
    if automatic:
        screen_src=out/"packaging/ios/Screen.m"
        screen_src.parent.mkdir(parents=True)
        screen=(donor/"packaging/ios/Screen.m").read_text()
        if bench:
            token='#include "ShadowMetadataScout.inc"'
            assert screen.count(token)==1
            screen=screen.replace(token,token+'\n#include "GaiaShadowBenchRead.inc"',1)
        screen_src.write_text(screen)
        geom=Path(__file__).resolve().parent.parent/"packaging/ios/Geometry.inc"
        revision=subprocess.check_output(["git","rev-parse","HEAD"],cwd=geom.parents[2],text=True).strip() if bench else "74274fd"
        stock_geom=subprocess.check_output(["git","show",revision+":packaging/ios/Geometry.inc"],cwd=geom.parents[2])
        if geom.read_bytes()!=stock_geom:
            raise ValueError("Unexpected stock renderer geometry source")
        (screen_src.parent/"Geometry.inc").write_text(geometry(stock_geom.decode(),independent=bench))
        screen_cmd=cmds[0]
        screen_cmd[1:1]=["-DG3_AIR_GAIA_SHADOW_AUTOSAMPLE=1"]
        if bench: screen_cmd.insert(1,"-DG3_AIR_GAIA_SHADOW_SAMPLE_BENCH=1")
        screen_cmd[screen_cmd.index("-c")+1]=str(screen_src)
        screen_obj=out/"Screen.m.o"
        screen_cmd[-1]=str(screen_obj)
        subprocess.run(screen_cmd,env=env,check=True)
        replacements[str(donor/"Screen.m.o")]=str(screen_obj)
        seal["objects"][screen_obj.name]=sha(screen_obj)
    link=[replacements[q] if q in replacements else str(binary) if q==str(donor/"capture43")
          else str(binary.with_suffix(".map")) if q==str(donor/"capture43.map") else q for q in link]
    subprocess.run(link,env=env,check=True)
    symbols=subprocess.check_output(["/usr/bin/nm","-u",binary],env=env,text=True)
    assert not any(x in symbols for x in ("_AudioQueue","_AudioDevice","_AudioUnit","_AudioOutput","_AVAudioEngine"))
    seal["host_parent"]=UNSIGNED
    seal["host"]=sha(binary)
    seal["objects"][new_obj.name]=sha(new_obj)
    if bench:
        source=Path(__file__).resolve().parent.parent/"packaging/ios/GaiaShadowSample.metal"
        ir=out/"GaiaShadowSample.air"
        library=out/"GaiaShadowSample.metallib"
        subprocess.run(["/usr/bin/xcrun","-sdk","macosx","metal","-c",source,"-o",ir],env=env,check=True)
        subprocess.run(["/usr/bin/xcrun","-sdk","macosx","metallib",ir,"-o",library],env=env,check=True)
        seal["bench_library_sha256"]=sha(library)
    (out/"link.json").write_text(json.dumps(seal,indent=2)+"\n")
    signed=out/"capture43-signed"
    shutil.copy2(binary,signed)
    subprocess.run(["/usr/bin/codesign","--force","--sign","-","--identifier",
                    "org.gow3pc.air.gaia-headless-test",signed],check=True)
    subprocess.run(["/usr/bin/codesign","--verify","--strict",signed],check=True)
    print(seal["host"],sha(signed))


if __name__=="__main__":
    mode=sys.argv[3] if len(sys.argv)==4 else ""
    build(Path(sys.argv[1]),Path(sys.argv[2]),mode in ("--automatic","--bench"),mode=="--bench")

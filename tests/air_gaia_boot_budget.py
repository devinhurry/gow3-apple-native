"""Count the existing isolated host's pre-ready and real gameplay time separately."""
from pathlib import Path
import json
import hashlib
import re
import subprocess
import sys
import time

READY = re.compile(rb"^20\d{2}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+ [^ ]+\[\d+:\d+\] Mac Metal 4 ready on [^,]+, split threshold (?:\d+|upstream)$",re.M)
BENCH_MODE="exact-loaded-gaia-eight-ground-points"
BENCH_POINTS="600:635,614:636,620:626,598:631,719:594,756:617,743:608,800:630"
ARMED=("gaia-shadow-bench armed=1 points="+BENCH_POINTS+" roi_verified=0").encode()
def bench_env(env, library):
    return env | {"G3_GAIA_SHADOW_SAMPLE_BENCH":BENCH_MODE,
                  "G3_GAIA_SHADOW_SAMPLE_POINTS":BENCH_POINTS,
                  "G3_GAIA_SHADOW_SAMPLE_LIBRARY":str(library)}

BOOT_SECONDS = 210
PLAY_SECONDS = 240
HARD_SECONDS = BOOT_SECONDS + PLAY_SECONDS
SENTINELS = ("gaia-shadow-native-roster2-sealed/capture43-signed",
             "gaia-shadow-autosample-sealed/capture43-signed",
             "gaia-shadow-bench-sealed/capture43-signed")


def budget(start, now, ready):
    if ready is not None and not start <= ready <= start+BOOT_SECONDS:
        return "startup-timeout", 0
    limit = min(start+HARD_SECONDS, (start+BOOT_SECONDS if ready is None else ready+PLAY_SECONDS))
    if now >= limit:
        return ("startup-timeout" if ready is None else "gameplay-timeout"), 0
    return ("startup" if ready is None else "gameplay"), limit-now


def progress(lines, bench, armed):
    for line in lines:
        if bench and line.startswith(b"gaia-shadow-bench "):
            if line!=ARMED or armed:
                raise ValueError("Invalid or duplicate host bench arm")
            armed=True
        if READY.fullmatch(line):
            if bench and not armed:
                raise ValueError("Metal ready without actual bench arm")
            return armed, True
    return armed, False


def wait_ready_then_gameplay(command, *, env, cwd, stdin, stdout, stderr, timeout):
    """Small scoped substitute only for the exact authorized lab subprocess."""
    binary=Path(command[0]).resolve()
    if not str(binary).endswith(SENTINELS) or timeout!=PLAY_SECONDS:
        raise ValueError("Not the authorized exact isolated Gaia proof")
    if not (cwd/"headless-control-ready.json").is_file() or env.get("G3_MAC_WINDOW") or env.get("G3_AIR_GAIA_HEADLESS")!="exact-isolated-autosave-dialog-once":
        raise ValueError("Missing isolated Gaia controls")
    bench=bool(env.get("G3_GAIA_SHADOW_SAMPLE_BENCH"))
    if binary.parent.name=="gaia-shadow-bench-sealed" or bench:
        library=binary.parent/"GaiaShadowSample.metallib"
        seal=json.loads((binary.parent/"link.json").read_text())
        if hashlib.sha256(library.read_bytes()).hexdigest()!=seal["bench_library_sha256"]:
            raise ValueError("Isolated sample library does not match its seal")
        if not bench or env!=bench_env(env,library):
            raise ValueError("Isolated sample mode, library and points must be explicit")
    started=time.monotonic()
    ready=None
    state="startup"
    process=None
    armed=False
    try:
        process=subprocess.Popen(command,env=env,cwd=cwd,stdin=stdin,stdout=stdout,stderr=stderr)
        with (cwd/"play.log").open("rb") as log:
            carry=b""
            armed=False
            while True:
                now=time.monotonic()
                state,remaining=budget(started,now,ready)
                if not remaining:
                    raise subprocess.TimeoutExpired(command,PLAY_SECONDS)
                if ready is None:
                    bytes_=log.read(64*1024)
                    data=carry+bytes_
                    end=data.rfind(b"\n")
                    complete=data[:end].split(b"\n") if end!=-1 else ()
                    armed, ready_marker = progress(complete, bench, armed)
                    if ready_marker:
                        ready=time.monotonic()
                        state,remaining=budget(started,ready,ready)
                        if not remaining:
                            raise subprocess.TimeoutExpired(command,BOOT_SECONDS)
                    carry=data[end+1:][-300:] if end!=-1 else data[-300:]
                rc=process.poll()
                if rc is not None:
                    return subprocess.CompletedProcess(command,rc)
                time.sleep(min(0.05,remaining))
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                state="cleanup-unconfirmed"
        (cwd/"startup-timing.json").write_text(json.dumps({
            "state":state,"ready":ready is not None,"bench_requested":bench,"bench_armed":armed,
            "process_pid":process.pid if process is not None else None,
            "process_exited":bool(process is not None and process.poll() is not None),
            "startup_seconds":round((ready if ready is not None else time.monotonic())-started,3),
            "total_seconds":round(time.monotonic()-started,3),
            "pre_ready_limit":BOOT_SECONDS,"post_ready_limit":PLAY_SECONDS,"hard_limit":HARD_SECONDS,
        })+"\n")


def install(base, out, unsigned, signed, automatic=False, bench=False):
    """Write a local copy of the existing verified harness; never edit wide."""
    code=base.read_text()
    old="try:code=subprocess.run([a.executable,a.rom,a.graphics,pair,a.bundle,user],env=env,cwd=a.out,"
    assert code.count(old)==1
    assert re.fullmatch(r"[0-9a-f]{64}",unsigned) and re.fullmatch(r"[0-9a-f]{64}",signed)
    code=code.replace(old,old.replace("subprocess.run","wait_ready_then_gameplay"),1)
    code=code.replace("import argparse","from air_gaia_boot_budget import wait_ready_then_gameplay\nimport argparse",1)
    for name,value in (("UNSIGNED",unsigned),("SIGNED",signed)):
        code,n=re.subn(rf'^{name}="[0-9a-f]{{64}}"$',f'{name}="{value}"',code,flags=re.M)
        if n!=1:raise ValueError("Unexpected exact runner signature constants")
    if automatic:
        old = '(a.out/".gaia-action-3.json").is_file()'
        assert code.count(old)==1
        code=code.replace(old,'bool(re.search(r"^feet-pixels candidate_bound_frame=\\d+ source_frame=\\d+ coverage=unknown visual_review_required=1$",text,re.M))',1)
    if bench:
        assert automatic and code.count('    started=time.monotonic()')==1
        code=code.replace("import wait_ready_then_gameplay","import wait_ready_then_gameplay, bench_env",1)
        code=code.replace("    started=time.monotonic()",
            '    env=bench_env(env,a.executable.resolve().parent/"GaiaShadowSample.metallib")\n'
            '    started=time.monotonic()',1)
    out.write_text(code)


if __name__=="__main__":
    install(Path(sys.argv[1]),Path(sys.argv[2]),sys.argv[3],sys.argv[4],"--automatic" in sys.argv[5:],"--bench" in sys.argv[5:])

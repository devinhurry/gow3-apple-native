#!/usr/bin/env python3
"""Compile private guest sources for iOS. Never load the Mac dylib on iOS."""
from concurrent.futures import ThreadPoolExecutor, as_completed
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "macos/launcher"))
sys.path.insert(0, str(HERE.parents[1] / "scripts"))
from build_community import SUPPORTED
from community import digest, valid_cache

SDKS = {"iphoneos": "arm64-apple-ios26.0", "macosx": "arm64-apple-macos26.0"}


def tool(sdk, *args):
    return subprocess.check_output(["xcrun", "--sdk", sdk, *args], text=True).strip()


def checked_profile(profile, resources, *, internal_proof=False):
    manifest = json.loads((resources / "build-manifest.json").read_text())
    if not valid_cache(profile, manifest["preparation_recipe"]):
        raise ValueError("Incomplete or mismatched prepared profile")
    report = json.loads((profile / "analysis.json").read_text())
    title = report["sfo"]["TITLE_ID"]
    settings = json.loads((profile / "profile.json").read_text())
    if (title != "CUSA01740" or report["source_sha256"] != SUPPORTED["regional_executables"][title]
            or settings["title_id"] != title or settings.get("dmem_mb") != 7104
            or settings["input"] != ([960,540] if internal_proof else [1280,720]) or settings["engine"] != 60):
        raise ValueError("Expected the CUSA01740 mobile profile")
    if internal_proof:
        manifest=json.loads((profile/"complete.json").read_text())
        files=manifest["files"]
        if (files.get("boot-linked.bin")!="4f55ba80b4d5db7336dbfef46e4b7e7b47fca00170561691ebb391a1787d3b49"
                or files.get("patches.bin")!="aa6520437a108f859128c69d41bd10b4d2c81a72b0d19afbcfb5e2c1ea5331d2"
                or settings.get("output")!=[960,540] or any(str(p.relative_to(profile)) not in files for p in (profile/"aot").glob("recomp*.c"))):
            raise ValueError("Unexpected sealed 540p local proof")
        from native_launch import validate_writes
        validate_writes((profile/"boot-linked.bin").read_bytes(),profile/"patches.bin")
    return title


def optimization(sdk, env=None, *, play=False):
    """Native Play defaults to -O3; the non-Play phone probe keeps -O1."""
    if sdk not in SDKS:
        raise ValueError("Unknown AOT target")
    env = os.environ if env is None else env
    if "G3_AOT_OPT" in env:
        level, source = env["G3_AOT_OPT"], "G3_AOT_OPT"
    elif sdk == "macosx" and "G3_MAC_AOT_OPT" in env:
        level, source = env["G3_MAC_AOT_OPT"], "G3_MAC_AOT_OPT"
    elif play and sdk == "iphoneos":
        level, source = "3", "native-play-default"
    else:
        level, source = ("3" if sdk == "macosx" else "1"), "pre-unification-default"
    if level not in ("1", "2", "3"):
        raise ValueError(source + " must be 1, 2 or 3")
    return level, source


def aot_options(play, env=os.environ):
    experiments = {}
    for key in ("G3_AOT_WAD_BUDGET", "G3_AOT_HALF_PARTICLES"):
        default = "1" if play and key == "G3_AOT_HALF_PARTICLES" else "0"
        setting = env.get(key, default)
        if setting not in ("0", "1"):
            raise ValueError(f"{key} must be 0 or 1")
        experiments[key] = setting == "1"
    return experiments


def build_objects(profile, resources, work, sdk, jobs, *, play=False, internal_proof=False, aspect_base=None):
    checked_profile(profile, resources, internal_proof=internal_proof)
    if aspect_base is not None:
        from paired_profiles import verify_profile
        from play_aspect import emit
        verify_profile(profile,540 if internal_proof else 720)
        work.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=work,prefix="aspect-") as tmp:
            emit((profile/"boot-linked.bin").read_bytes(),aspect_base,
                 (resources/"Recompiler/bin/gow3-aot-recomp").resolve(),Path(tmp),
                 "gow3PlayFocalScale",adaptive=True)
            return compile_units(Path(tmp)/"aot",resources,work,sdk,jobs,play)
    return compile_units(profile/"aot",resources,work,sdk,jobs,play)


def compile_units(src,resources,work,sdk,jobs,play):
    sources = sorted(src.glob("recomp*.c"))
    if len(sources) < 2 or sources[0].name != "recomp.c":
        raise ValueError("Missing local guest C sources in " + str(src))
    include = resources / "Recompiler/include"
    # Keep the baseline objects available for repeatable Mac comparisons.
    # Preserve the recompiler's strict floating point and aliasing assumptions.
    level, selection = optimization(sdk, play=play)
    destination = work / sdk / ("aot" if level == "1" else "aot-O"+level)
    destination.mkdir(parents=True, exist_ok=True)
    flags = [tool(sdk, "-f", "clang"), "-target", SDKS[sdk],
             "-isysroot", tool(sdk, "--show-sdk-path"), "-std=gnu11", "-O"+level,
             "-fno-strict-aliasing", "-ffp-contract=off", "-fvisibility=hidden",
             "-I" + str(include / "src"), "-I" + str(include / "decoder")]
    experiments = aot_options(play)
    (destination / "aot-policy.json").write_text(json.dumps({
        "sdk": sdk, "target": SDKS[sdk], "level": level, "selection": selection,
        "experiments": experiments, "compiler_flags": flags, "compiler_version": subprocess.check_output(
            [flags[0], "--version"], text=True).splitlines()[0]}, indent=2) + "\n")
    inputs = hashlib.sha256(json.dumps(flags).encode())
    inputs.update(subprocess.check_output([flags[0], "--version"]))
    for header in sorted(include.rglob("*.h")):
        inputs.update(str(header.relative_to(include)).encode() + b"\0" + header.read_bytes())

    if experiments["G3_AOT_WAD_BUDGET"]:
        import wad_budget
        tuned = destination / "wad"
        tuned.mkdir(exist_ok=True)
        for name in wad_budget.UNITS:
            (tuned/name).write_bytes(wad_budget.expand(src/name))
        sources = [tuned/p.name if p.name in wad_budget.UNITS else p for p in sources]

    if experiments["G3_AOT_HALF_PARTICLES"]:
        import particle_mode
        half = destination / "half" / particle_mode.UNIT
        half.parent.mkdir(exist_ok=True)
        half.write_bytes(particle_mode.enable_half_resolution(src/half.name))
        sources = [half if p.name == half.name else p for p in sources]

    def compile_source(source):
        signature = inputs.copy()
        signature.update(source.read_bytes())
        target = destination / (source.stem + ".o")
        receipt = target.with_suffix(".json")
        if receipt.is_file() and target.is_file():
            saved = json.loads(receipt.read_text())
            if saved["key"] == signature.hexdigest() and saved["object"] == digest(target):
                return "reused"
        temp = target.with_suffix(".tmp")
        subprocess.run([*flags, "-c", source, "-o", temp], check=True)
        temp.replace(target)
        receipt.write_text(json.dumps({"key": signature.hexdigest(), "object": digest(target)}))
        return "built"

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        tasks = {pool.submit(compile_source, src): src for src in sources}
        for i, task in enumerate(as_completed(tasks), 1):
            print(sdk, i, "/", len(tasks), task.result(), tasks[task].name, flush=True)
    return [destination / (source.stem + ".o") for source in sources]


def configure(work):
    for key, name in (("TMPDIR", "tmp"), ("CLANG_MODULE_CACHE_PATH", "clang-cache")):
        path = work.resolve() / name
        path.mkdir(parents=True, exist_ok=True)
        os.environ[key] = str(path) + "/"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for path in ("resources", "profile", "work"):
        parser.add_argument("--" + path, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--sdk", choices=SDKS, nargs="+", default=list(SDKS))
    args = parser.parse_args()
    configure(args.work)
    for sdk in args.sdk:
        build_objects(args.profile, args.resources, args.work, sdk, args.jobs)

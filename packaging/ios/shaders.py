#!/usr/bin/env python3
"""Rebuild locally discovered SPIR-V programs for Metal on iPhone."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess

from aot import configure, tool


def entry_point(data):
    if len(data) < 24 or len(data) % 4 or data[:4] != b"\x03\x02#\x07":
        raise ValueError("Bad SPIR-V module")
    offset = 20
    while offset < len(data):
        op, count = struct.unpack_from("<HH", data, offset)
        end = offset + 4 * count
        if not count or end > len(data):
            raise ValueError("Truncated SPIR-V instruction")
        if op == 15 and count >= 4:
            stage = struct.unpack_from("<I", data, offset + 4)[0]
            value, terminator, _ = data[offset + 12:end].partition(b"\0")
            if stage > 5 or not terminator or not value:
                raise ValueError("Unsupported SPIR-V execution model or entry point")
            name = value.decode("ascii")
            return ("vert", "tesc", "tese", "geom", "frag", "comp")[stage], name
        offset = end
    raise ValueError("SPIR-V has no entry point")


def compile_library(cache, work, jobs):
    cross = shutil.which("spirv-cross")
    if not cross:
        raise RuntimeError("Install the spirv-cross CLI to convert the local shader cache")
    files = sorted(cache.glob("0x*.spv"))
    if not files:
        raise ValueError("Warm the Mac shader cache first")
    out = work / "shaders"
    out.mkdir(parents=True, exist_ok=True)
    metal = tool("iphoneos", "-f", "metal")
    version = subprocess.check_output([metal, "--version"])
    version += hashlib.sha256(Path(cross).read_bytes()).digest()
    version += Path(__file__).read_bytes()
    flags = ["-target", "air64-apple-ios26.0", "-std=metal4.0", "-fno-fast-math", "-c"]

    def translate(path):
        source = path.read_bytes()
        stage, orig = entry_point(source)
        ident = "g3_" + path.stem[2:]
        if not ident.isidentifier():
            raise ValueError("Unexpected SPIR-V cache filename")
        result = dict(stage=stage, function=ident, source=path.name,
                      sha256=hashlib.sha256(source).hexdigest())
        receipt = out / (ident + ".key")
        key = hashlib.sha256(version + ident.encode() + source).hexdigest()
        air = out / (ident + ".air")
        ms = out / (ident + ".metal")
        if receipt.exists() and air.exists() and ms.exists() and receipt.read_text() == key:
            return result
        try:
            code = subprocess.run([cross, "--msl", "--msl-ios", "--msl-version", "40000",
                                   "--rename-entry-point", orig, ident, stage, "-"],
                                  input=source, capture_output=True, check=True).stdout
            ms.write_bytes(code)
            subprocess.run([metal, *flags, ms.name, "-o", air.name],
                           cwd=out, capture_output=True, check=True)
            receipt.write_text(key)
        except subprocess.CalledProcessError as exc:
            result["error"] = exc.stderr.decode(errors="replace")[:1600]
        return result

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        results = []
        for n, item in enumerate(pool.map(translate, files), 1):
            results.append(item)
            if n == 1 or n % 100 == 0:
                print(n, "/", len(files), "compiled", sum("error" not in x for x in results),
                      item.get("error", "")[:160], flush=True)
    skipped = [r for r in results if "error" in r]
    compiled = [r for r in results if "error" not in r]
    (work / "shader-errors.json").write_text(json.dumps(skipped, indent=2))
    if skipped or not compiled:
        raise ValueError("Some shaders did not compile. See shader-errors.json")
    lib = out / "guest.metallib"
    linker = tool("iphoneos", "-f", "metallib")
    display = out / "display.metallib"
    subprocess.run([metal, *flags, Path(__file__).resolve().with_name("Display.metal"),
                    "-o", "display.air"], cwd=out, check=True)
    subprocess.run([linker, "display.air", "-o", display.name], cwd=out, check=True)
    subprocess.run([linker, *(item["function"] + ".air" for item in compiled), "-o", lib.name],
                   cwd=out, check=True)
    manifest = dict(target="iphoneos", minimum_os="26.0", metal="4.0", title="CUSA01740", programs=compiled,
                    display_sha256=hashlib.sha256(display.read_bytes()).hexdigest(),
                    deferred=[r["source"] for r in skipped],
                    sha256=hashlib.sha256(lib.read_bytes()).hexdigest())
    (out / "guest.json").write_text(json.dumps(manifest, indent=2))
    print("Compiled", len(compiled), "Metal functions. Deferred", len(skipped), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=3)
    args = parser.parse_args()
    configure(args.work)
    compile_library(args.cache, args.work, args.jobs)

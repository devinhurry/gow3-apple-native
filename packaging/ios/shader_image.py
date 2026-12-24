#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build or inspect one external Play shaders.img without changing the input image."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile

import pso_seed

NATIVE = "graphics/native.plist"
FINGERPRINT = "graphics/fingerprint.txt"
SOURCE_SEED = Path(__file__).with_name("pso_manifest.tsv")
NATIVE_LIMIT = 512 << 20
LIMIT = 8 << 30  # Includes the seekable specialization bank. Never read it into a plist.
COMPATIBILITY = dict(title="CUSA01740", target="iphoneos", minimum_os="26.0",
                     metal="4.0", format="gow3-play-1")


def resources(touchnx):
    if touchnx is not None:
        sys.path.insert(0, str(touchnx.resolve()))
    from tools import resource_files
    return resource_files


def identities(entries):
    # TouchNX tools/graphics_catalog.py shader_identity. Older supported
    # checkouts only ship the DMROMFS reader, so retain its canonical JSON
    # contract here too. Names are relative to the graphics payload.
    files = {}
    # TouchNX base_fingerprint uses sorted seed names, NUL and raw file
    # digests. GOW3 has nested graphics paths and no separate PSO lists.
    seed = hashlib.sha256()
    for path, span in sorted(entries.items()):
        if not path.startswith("graphics/"):
            raise ValueError("Unexpected shader image member: " + path)
        name = path[len("graphics/"):]
        if name.startswith(("pipelines-", "pso_")) or name in (
                "fingerprint.txt", "indexed-graphics.json", "seed-manifest.json"):
            continue
        h = hashlib.sha256()
        for chunk in span.chunks():
            h.update(chunk)
        seed.update(name.encode() + b"\0" + h.digest())
        files[name] = dict(size=span.size, sha256=h.hexdigest())
    body = dict(compatibility=COMPATIBILITY, files=files)
    shader_id = hashlib.sha256(json.dumps(body, ensure_ascii=False, sort_keys=True,
                                          separators=(",", ":")).encode()).hexdigest()
    return shader_id, seed.hexdigest()


def native_payload(packed):
    result = plistlib.loads(packed)
    if (not isinstance(result, dict) or not isinstance(result.get("library"), bytes)
            or not result["library"].startswith(b"MTLB")
            or any(not isinstance(result.get(k), dict)
                   for k in ("layouts", "variants", "fetches", "compiled"))):
        raise ValueError("Invalid shaders.img Metal library or binding tables")
    return result


def _inspect(touchnx, image):
    if not 0 < image.stat().st_size <= LIMIT:
        raise ValueError("Invalid shaders.img size")
    entries = resources(touchnx).dm_entries(image)
    if NATIVE not in entries or FINGERPRINT not in entries:
        raise ValueError("Use the combined Play shaders.img with graphics/native.plist and fingerprint.txt")
    if not 0 < entries[NATIVE].size <= NATIVE_LIMIT or entries[FINGERPRINT].size != 65:
        raise ValueError("Invalid shaders.img supplement or fingerprint size")
    shader_id, number = identities(entries)
    if b"".join(entries[FINGERPRINT].chunks()) != (number + "\n").encode("ascii"):
        raise ValueError("shaders.img fingerprint does not match its contents")
    if pso_seed.MEMBER in entries:
        entry = entries[pso_seed.MEMBER]
        if not 0 < entry.size <= pso_seed.LIMIT:
            raise ValueError("Invalid packaged PSO seed size")
        pso_seed.parse(b"".join(entry.chunks()), pso_seed.SEED_MAGIC, shader_id)
    raw = b"".join(entries[NATIVE].chunks())
    native_payload(raw)
    with image.open("rb") as stream:
        whole = hashlib.file_digest(stream, "sha256").digest()
    return raw, dict(shader_id=shader_id, seed_fingerprint=number,
                     native=hashlib.sha256(raw).digest(), shader_image_sha256=whole)


def image_pins(touchnx, image):
    return _inspect(touchnx, image)[1]


def read_native(touchnx, image, pins):
    raw, expected = _inspect(touchnx, image)
    for name, value in expected.items():
        if pins.get(name) != value:
            raise ValueError("shaders.img differs from Pair.plist: " + name)
    if "graphics_integrity" in pins:
        from graphics_integrity import runtime_pins
        if (plistlib.dumps(pins["graphics_integrity"],fmt=plistlib.FMT_BINARY) !=
                plistlib.dumps(runtime_pins(resources(touchnx).dm_entries(image)),fmt=plistlib.FMT_BINARY)):
            raise ValueError("Signed runtime member pins differ from paired volume")
    return raw


def route_native(entries, manifest, bank, destination):
    """Pin the actual recipes requiring register-based specialization."""
    from shader_coverage import runtime_plan
    import shader_requirements
    from metal_exports import inspect_library

    required = shader_requirements.load(manifest, shader_requirements.SCHEMA)
    if bank["requirements_sha256"] != required["sha256"]:
        raise ValueError("Mismatched shader requirements for specialization routes")
    def read(name, limit):
        entry = entries["graphics/"+name]
        if not 0 < entry.size <= limit:
            raise ValueError("Invalid graphics member size " + name)
        return b"".join(entry.chunks())
    extra = native_payload(read("native.plist", NATIVE_LIMIT))
    banks = dict(guest=inspect_library(read("guest.metallib", 256 << 20)),
                 supplement=inspect_library(extra["library"]))
    recipes = {}
    for row in json.loads(read("guest.json", 8 << 20))["programs"]:
        name = row["function"]
        key = "ShaderCatalog/"+name[3:]+".recipe"
        if "graphics/"+key in entries:
            recipes[name] = read(key, 16384)
    recipes.update(extra["layouts"])
    ids = {key for obj in bank["objects"] for key in obj["ids"]}
    plan, _ = runtime_plan(required, banks, recipes, extra["variants"], extra["fetches"], ids)
    extra["routes"] = plan
    destination.write_bytes(plistlib.dumps(extra, fmt=plistlib.FMT_BINARY))
    print("Checked recipes", len(plan["checked"]), "embedded draw pairs", len(plan["pairs"])//16, flush=True)


def pack(touchnx, base, native, output, *, prebake=None, requirements=None, pso_manifest=None):
    """Stream the original spans and the compiler output through TouchNX's packer."""
    seed_source = SOURCE_SEED if pso_manifest is None else pso_manifest
    if output.is_symlink() or any(output.resolve() == p.resolve() for p in (base, native, prebake, requirements, seed_source) if p):
        raise ValueError("Keep the source shader image and compiler output separate from the release")
    if not 0 < base.stat().st_size <= LIMIT or (native and not 0 < native.stat().st_size <= NATIVE_LIMIT):
        raise ValueError("Invalid shader input size")
    rf = resources(touchnx)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp)
        # One sequential source read also avoids thousands of NAS round trips.
        source = stage / "base.img"
        shutil.copyfile(base, source)
        entries = rf.dm_entries(source)
        if NATIVE in entries or FINGERPRINT in entries:
            image_pins(touchnx, source)
        for required in ("guest.metallib", "display.metallib", "guest.json", "AssetIndex/programs.tsv"):
            if "graphics/"+required not in entries:
                raise ValueError("Missing base graphics payload: " + required)
        if native is not None:
            entries[NATIVE] = rf.Span(native)
        elif NATIVE not in entries:
            raise ValueError("A prebake or PSO seed update needs an existing combined image or --native")
        if prebake is not None:
            from prebake_index import MEMBER, inspect
            bank = inspect(prebake)
            entries[MEMBER] = rf.Span(prebake)
            if requirements:
                routed = stage/"routed.plist"
                route_native(entries, requirements, bank, routed)
                entries[NATIVE] = rf.Span(routed)
            elif any(row["stage"] == "compute" for row in bank["objects"]):
                raise ValueError("A compute-capable bank requires --requirements for checked routing")
            elif "routes" in native_payload(b"".join(entries[NATIVE].chunks())):
                raise ValueError("Regenerating a routed bank requires --requirements")
        elif requirements:
            raise ValueError("State-checked routes require --prebake")
        shader_id, number = identities(entries)
        if not 0 < seed_source.stat().st_size <= pso_seed.LIMIT:
            raise ValueError("Invalid source PSO seed size")
        seed = seed_source.read_bytes()
        if pso_manifest is None:
            matched_seed = pso_seed.skip_unrelated_default(seed, shader_id)
            if matched_seed != seed:
                print("PSO seed not bundled: source seed belongs to another shader_id", file=sys.stderr)
            seed = matched_seed
        rows = pso_seed.parse(seed, pso_seed.SEED_MAGIC, shader_id)
        if rows:
            from metal_exports import exports
            def read_bank(name):
                part = entries["graphics/" + name]
                if not 0 < part.size <= NATIVE_LIMIT:
                    raise ValueError("Invalid PSO seed Metal bank size")
                return b"".join(part.chunks())
            banks = (exports(read_bank("guest.metallib")), exports(native_payload(read_bank("native.plist"))["library"]))
            pso_seed.parse(seed, pso_seed.SEED_MAGIC, shader_id, banks)
        seed_path = stage / "pso_manifest.tsv"
        seed_path.write_bytes(seed)
        entries[pso_seed.MEMBER] = rf.Span(seed_path)
        stamp = stage / "fingerprint.txt"
        stamp.write_bytes((number + "\n").encode("ascii"))
        entries[FINGERPRINT] = rf.Span(stamp)
        packed = stage / "shaders.img"
        rf.pack(packed, entries)
        pins = image_pins(touchnx, packed)
        if pins["shader_id"] != shader_id or pins["seed_fingerprint"] != number:
            raise ValueError("Shader inputs changed during packing")
        packed.replace(output)
    print(f"shaders.img [{number[:6]}] {number}  {output}", flush=True)
    return pins


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--touchnx", type=Path, required=True)
    parser.add_argument("--image", type=Path, required=True, help="Base image or combined image to inspect")
    parser.add_argument("--native", type=Path, help="iPhoneOS metal/native.plist from the Play compiler")
    parser.add_argument("--prebake", type=Path, help="Checked prebake_shaders.py output")
    parser.add_argument("--requirements", type=Path, help="Original static requirements for state-checked routing")
    parser.add_argument("--pso-manifest", type=Path, help="Reviewed portable PSO seed; can repack a combined image alone")
    parser.add_argument("--out", type=Path, help="New shaders.img file")
    args = parser.parse_args()
    if bool(args.native or args.prebake or args.pso_manifest) != bool(args.out):
        parser.error("Use --out with --native, --prebake and/or --pso-manifest, or omit them all to inspect")
    if args.out:
        pins = pack(args.touchnx, args.image, args.native, args.out, prebake=args.prebake,
                    requirements=args.requirements, pso_manifest=args.pso_manifest)
    else:
        pins = image_pins(args.touchnx, args.image)
    print(json.dumps(dict(number=pins["seed_fingerprint"][:6], seed_fingerprint=pins["seed_fingerprint"],
                          shader_id=pins["shader_id"],
                          sha256=pins["shader_image_sha256"].hex()), indent=2))


if __name__ == "__main__":
    main()

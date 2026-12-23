# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile local Metal 4 utilities and optional offline shader cache additions."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess

from aot import HERE, tool
from shaders import entry_point


def layout(meta, shader):
    """Export locations only. Drop guest addresses, walker code and raw cache entries."""
    offset = meta.find(struct.pack("<Q", shader), 512)
    if (offset < 0 or len(meta) < offset + 40 or meta[:8] != struct.pack("<II", 0x41520011, 33)
            or meta[332:336] != b"0000"):
        raise ValueError("Unsupported local shader metadata")
    words, = struct.unpack_from("<Q", meta, offset+32)
    # G3L2 encodes source-table length in one byte. The emitted layout
    # packs selected descriptors, bounded separately to 12 of each type.
    if not 16 <= words <= 255:
        raise ValueError("Unexpected descriptor table")
    base, = struct.unpack_from("<I", meta, 28)
    # The arm64 cache stores resource locations in InfoPersistent. Extract
    # just the fixed table offsets. Never package or run a cache walker.
    locations = {i: (255, i) for i in range(16)}
    if words > 16:
        start = offset + 40 + words*4 + 32
        if meta[start:start+4] != b"SRTB":
            raise ValueError("Missing shader table mapping")
        table = None
        at = start + 4
        while at + 4 <= len(meta):
            op, = struct.unpack_from("<I", meta, at)
            at += 4
            if op == 0:
                break
            if op == 1 and table is None:
                table, = struct.unpack_from("<I", meta, at)
                at += 4
            elif op == 3:
                table = None
            elif op == 4 and table is not None:
                src, dst = struct.unpack_from("<II", meta, at)
                at += 8
                if table > 14 or dst >= words or src > 65535:
                    return None
                locations[dst] = (table, src)
            else:
                return None
    descriptors = bytearray()
    for tag, index, stride, size_at, width in ((0, 6480, 44, 4736, 4), (1, 4696, 64, 632, 8),
                                              (2, 608, 36, 48, 4)):
        count, = struct.unpack_from("<Q", meta, offset-size_at)
        if count > 12:
            return None
        for i in range(count):
            pos = offset-index+i*stride
            if tag == 0 and meta[pos+16] != 0:
                continue  # Only guest buffers have descriptor locations.
            if tag == 0 and meta[pos+17]:
                return None  # Never map writable guest buffers to read-only snapshots.
            slots = struct.unpack_from("<" + str(width) + "H", meta, pos)
            if slots[0] not in locations or meta[pos+2*width] != (1<<width)-1:
                return None
            table, source = locations[slots[0]]
            if any(locations.get(dw) != (table, source+j) for j, dw in enumerate(slots)):
                return None
            descriptors.extend(struct.pack("<BBH", tag, table, source))
    attr = b""
    classes = b""
    fetch, = struct.unpack_from("<Q", meta, 460)
    if fetch == 40:
        count, = struct.unpack_from("<Q", meta, 474)
        if count > 12:
            raise ValueError("Unsupported fetch count")
        attr = meta[482:482+count*9]
        classes_at = 482 + count*9
        if struct.unpack_from("<Q", meta, classes_at)[0] != count:
            return None
        classes = bytes(meta[classes_at+12+i*12] for i in range(count))
    elif fetch:
        raise ValueError("Unknown fetch layout")
    return (struct.pack("<4sQBBBB", b"G3L2", shader, words, len(descriptors)//4, base, len(attr)//9)
            + descriptors + attr + classes)


def sidecar(path, shader, stage):
    """Read an offline PS4 Native layout paired with its exact SPIR-V."""
    raw = path.with_suffix(".g3l").read_bytes()
    digest, record = raw[:32], raw[32:]
    if len(record) < 16 or digest != hashlib.sha256(path.read_bytes()).digest():
        raise ValueError(f"Stale shader layout for {path.name}")
    magic, program, words, resources, base, attrs = struct.unpack_from("<4sQBBBB", record)
    if (program != shader or words < 16 or len(record) != 16+4*resources+10*attrs
            or attrs > 12 or base > 12 or (stage, magic) not in
            (("vert", b"G3L2"), ("frag", b"G3P2")) or (stage == "frag" and (attrs or base))):
        raise ValueError(f"Invalid shader layout for {path.name}")
    counts = [0, 0, 0]
    for kind, slot, offset in struct.iter_unpack("<BBH", record[16:16+4*resources]):
        if (kind >= 3 or (slot > 14 and slot != 255) or
                (slot == 255 and offset+(8 if kind == 1 else 4) > 16)):
            raise ValueError(f"Invalid descriptor in {path.name}")
        counts[kind] += 1
    if max(counts) > 12:
        raise ValueError(f"Too many descriptors in {path.name}")
    return record


def programs(cache):
    """Use one capture per permutation, including its matching metadata."""
    selected = {}
    for folder in os.fspath(cache).split(os.pathsep):
        if folder:
            for path in Path(folder).glob("0x????????????????_[0-9]*.spv"):
                selected.setdefault(path.name, path)
    return [selected[name] for name in sorted(selected)]


def final_msl(source: bytes) -> bytes:
    """Mac offline equivalent of ps4-native-mac FinalMslStr's arithmetic pass.

    ps4_gnm_draw.mm:3281-3288 at 40062a1 removes precisely this attribute.
    Keep the separate fma helper bodies, their call sites and strict math.
    Position invariance is a separate policy shared by all vertex variants.
    """
    return source.replace(b"[[clang::optnone]] ", b"")


def compile_extra(work, sdk, jobs, cache=None, known=None):
    out = work / sdk / "metal"
    out.mkdir(parents=True, exist_ok=True)
    metal = tool(sdk, "-f", "metal")
    target = "air64-apple-ios26.0" if sdk == "iphoneos" else "air64-apple-macos26.0"
    flags = [metal, "-target", target, "-std=metal4.0", "-fno-fast-math", "-c"]
    version = subprocess.check_output([metal, "--version"]) + Path(__file__).read_bytes()
    known = known or {}
    variants = {}
    layouts = {}
    fetches, imported, specialized = {}, {}, {}
    extra = []
    positions = []
    if cache:
        cross = shutil.which("spirv-cross")
        if not cross:
            raise RuntimeError("Install spirv-cross for offline shader imports")
        version += hashlib.sha256(Path(cross).read_bytes()).digest()
        for path in programs(cache):
            shader = int(path.name[2:18], 16)
            name = "g3_" + path.stem[2:]
            permutation = int(path.stem[19:])
            key = shader ^ ((permutation + 0x9e3779b9 + (shader << 12) + (shader >> 4)) & 0xffffffffffffffff)
            meta = path.with_name(f"0x{key:016x}.meta")
            stage = entry_point(path.read_bytes())[0]
            if path.with_suffix(".g3l").is_file():
                layouts[name] = sidecar(path, shader, stage)
            elif meta.exists():
                metadata = meta.read_bytes()
                record = layout(metadata, shader)
                if record:
                    layouts[name] = record
                    if sdk == "macosx" and stage == "vert":
                        from vertex_fetch import vertex_fetch
                        table = vertex_fetch(metadata, shader, record)
                        if record[15] and not table:
                            raise ValueError(f"Unsupported vertex specialization for {name}")
                        if table:
                            fetches[name] = table
            if sdk == "macosx" and stage == "vert" and name in layouts and layouts[name][15]:
                # Offline vertex reuses in compile_missing.py copy the exact
                # binary and recipe. Only the guest program id may differ.
                identity = (hashlib.sha256(path.read_bytes()).digest(), layouts[name][12:])
                if name in fetches:
                    if specialized.setdefault(identity, fetches[name]) != fetches[name]:
                        raise ValueError(f"Ambiguous vertex specialization for {name}")
                else:
                    imported[name] = identity
            if stage == "vert":
                positions.append(path)
            selected = known.get(hashlib.sha256(path.read_bytes()).hexdigest())
            if selected and selected.rsplit("_", 1)[0] == name.rsplit("_", 1)[0]:
                if name != selected:
                    variants[name] = selected
            else:
                extra.append(path)
        for name, identity in imported.items():
            if identity not in specialized:
                raise ValueError(f"Missing original fetch metadata for imported {name}")
            fetches[name] = specialized[identity]
        if not layouts:
            raise ValueError("Expected a local SPIR-V cache with matching layout metadata")

    def compile_one(path, adapt=False):
        name = "g3_" + path.stem[2:] if path.suffix == ".spv" else path.stem
        if adapt:
            name = "clip_" + name
        source = path.read_bytes()
        key = hashlib.sha256(version + source + name.encode()).hexdigest()
        stamp = out / (name + ".key")
        air = out / (name + ".air")
        if stamp.exists() and air.exists() and stamp.read_text() == key:
            return air
        if path.suffix == ".spv":
            stage, orig = entry_point(source)
            source = subprocess.run([cross, "--msl", "--msl-ios", "--msl-version", "40000",
                                     "--rename-entry-point", orig, name, stage, "-"],
                                    input=source, stdout=subprocess.PIPE, check=True).stdout
            if sdk == "macosx":
                source = final_msl(source)
            if adapt:
                # GNM can change clip space and the sign of either viewport
                # scale between draws without changing the vertex program.
                begin = (name + "(").encode()
                if source.count(begin) != 1 or b"return out;" not in source or b"out.gl_Position" not in source:
                    raise ValueError(f"Unrecognized SPIRV-Cross output for {name}")
                source = source.replace(begin, begin + b"constant float4& g3_view [[buffer(28)]], ")
                source = source.replace(b"return out;", b"out.gl_Position.xy *= g3_view.xy; "
                                        b"out.gl_Position.z = dot(out.gl_Position.zw, g3_view.zw); return out;")
        ms = out / (name + ".metal")
        ms.write_bytes(source)
        subprocess.run([*flags, ms, "-o", air], cwd=out, check=True)
        stamp.write_text(key)
        return air

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        objects = list(pool.map(compile_one, [HERE / "Video.metal", *extra]))
        objects += list(pool.map(lambda p: compile_one(p, True), positions))
    lib = out / "mobile.metallib"
    subprocess.run([tool(sdk, "-f", "metallib"), *objects, "-o", lib], cwd=out, check=True)
    data = out / "native.plist"
    package = {"library": lib.read_bytes(), "layouts": layouts, "variants": variants}
    if sdk == "macosx":
        package["fetches"] = fetches
    data.write_bytes(plistlib.dumps(package, fmt=plistlib.FMT_BINARY))
    print(f"Native Metal 4 supplement: {len(extra)} programs, {len(positions)} viewport variants, {len(variants)} selected variants, {len(layouts)} binding layouts", flush=True)
    return data

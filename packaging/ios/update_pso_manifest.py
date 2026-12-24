#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Review actual Play capture TSVs and optionally write a portable PSO seed."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import tempfile

from metal_exports import exports
import pso_seed
import shader_image


def bounded(path):
    with path.open("rb") as stream:
        data = stream.read(pso_seed.LIMIT + 1)
    if len(data) > pso_seed.LIMIT:
        raise ValueError(f"{path}: exceeds runtime byte limit")
    return data


def update(touchnx, image, pair, base, captures, output=None):
    if pair.stat().st_size > 1 << 20:
        raise ValueError("unexpected size of paired build receipt")
    pins = plistlib.loads(pair.read_bytes())
    if not isinstance(pins, dict) or pins.get("play") is not True:
        raise ValueError("use an actual Play Game/Pair.plist receipt")
    if "bundled_pso" in pins:
        from shader_package import graphics_pins_for_inspection
        pins=graphics_pins_for_inspection(pins,image)
    native = shader_image.native_payload(shader_image.read_native(touchnx, image, pins))
    sid = pins["shader_id"]
    guest = shader_image.resources(touchnx).dm_entries(image)["graphics/guest.metallib"]
    if not 0 < guest.size <= 256 << 20:
        raise ValueError("invalid paired guest Metal library")
    banks = (exports(b"".join(guest.chunks())), exports(native["library"]))
    with image.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").digest() != pins["shader_image_sha256"]:
            raise ValueError("shader image changed while deriving export metadata")
    groups = []
    base_path = shader_image.SOURCE_SEED if base is None else base
    for path, magic in [(base_path, pso_seed.SEED_MAGIC), *((p, pso_seed.CAPTURE_MAGIC) for p in captures)]:
        try:
            data = bounded(path)
            if base is None and magic == pso_seed.SEED_MAGIC:
                data = pso_seed.skip_unrelated_default(data, sid)
            groups.append(pso_seed.parse(data, magic, sid, banks))
        except (UnicodeError, ValueError) as e:
            raise ValueError(f"{path}: {e}") from e
    rows = pso_seed.merge_rows(groups)
    result = pso_seed.encode(rows, sid)
    if output is not None:
        if output.is_symlink() or output.resolve() in {p.resolve() for p in [image, pair, *captures]}:
            raise ValueError("output cannot replace a receipt, capture, shader image or symlink")
        output.parent.mkdir(parents=True, exist_ok=True)
        if not output.exists() or output.read_bytes() != result:
            with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as stream:
                temporary = Path(stream.name)
                try:
                    stream.write(result)
                    stream.flush()
                    os.fsync(stream.fileno())
                except BaseException:
                    temporary.unlink(missing_ok=True)
                    raise
            try:
                os.replace(temporary, output)
            finally:
                temporary.unlink(missing_ok=True)
    return {"shader_id": sid, "counts": {k: sum(r.startswith(k+"\t") for r in rows) for k in ("R", "C")},
            "duplicates": sum(map(len, groups))-len(rows), "output": str(output) if output else None}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--touchnx", required=True, type=Path)
    p.add_argument("--image", required=True, type=Path, help="matching full paired shaders.img")
    p.add_argument("--pair", required=True, type=Path, help="matching Game/Pair.plist build receipt")
    p.add_argument("--base", type=Path, help="Explicitly supplied base must match; unrelated repository default is omitted")
    p.add_argument("--capture", required=True, action="append", type=Path, help="actual pso_seed_capture.tsv; repeat in encounter order")
    p.add_argument("--output", type=Path, help="explicit write destination; omit to check only")
    a = p.parse_args()
    try:
        report = update(a.touchnx, a.image, a.pair, a.base, a.capture, a.output)
    except (ValueError, OSError, KeyError) as e:
        p.error(str(e))
    print(json.dumps(report, ensure_ascii=False, sort_keys=True))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Recompile light-list vertices in a combined Play image and re-pair its PSO seed."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import tempfile

import prebake_index as index
import prebake_shaders
from prebake_metal import PrebakeMetal
from vertex_lighting import uniform_lights
import pso_seed
import shader_image


def rebuild(span, output, compile_vertex):
    """Keep route order and compressed GCN blobs byte-for-byte, including aliases."""
    routes, objects = index.tables(span)
    table = index.HEADER.size + sum(index.ROUTE.size for _ in routes)
    mappings, emitted = {}, {}
    with span.path.open('rb') as source, output.open('xb') as dest:
        def read(off, size, digest):
            data = os.pread(source.fileno(), size, span.offset + off)
            if len(data) != size or index.sha(data) != digest:
                raise ValueError("Prebake payload changed during compilation")
            return data

        source.seek(span.offset)
        dest.write(source.read(table))
        cursor = table + len(objects) * index.OBJECT.size
        for n, record in enumerate(objects):
            owner, bo, lo, bs, ls, code, stage, ch, bh, lh = record
            blob = read(bo, bs, bh)
            if stage == 1:
                lib = compile_vertex(n)
                digest = index.sha(lib) if lib else lh
                if mappings.setdefault(lh, digest) != digest:
                    raise ValueError("Ambiguous vertex library remapping")
            else:
                lib, digest = None, lh
            dest.seek(cursor)
            dest.write(blob)
            if digest not in emitted:
                if lib is None:
                    lib = read(lo, ls, lh)
                emitted[digest] = dest.tell(), len(lib)
                dest.write(lib)
            offset, length = emitted[digest]
            end = dest.tell()
            dest.seek(table + n * index.OBJECT.size)
            dest.write(index.OBJECT.pack(owner, cursor, offset, bs, length, code, stage, ch, bh, digest))
            cursor = end
    return {a.hex(): b.hex() for a, b in mappings.items() if a != b}


def retarget(seed, old, new, mapping):
    rows = pso_seed.parse(seed, pso_seed.SEED_MAGIC, old)
    for kind, row in rows:
        if kind == 'R' and row[1][0][0] == 3:
            vs = row[1][0]
            vs[1] = mapping.get(vs[1], vs[1])
    return pso_seed.encode(pso_seed.merge_rows([rows]), new)


def refresh(args):
    if args.out.exists() or args.out.is_symlink():
        raise ValueError("Use a new directory for the paired output")
    pins = shader_image.image_pins(args.touchnx, args.image)
    old = pins["shader_id"]
    seed = shader_image.bundled_seed(args.touchnx, args.image, old)
    rf = shader_image.resources(args.touchnx)
    entries = rf.dm_entries(args.image)
    if args.extra_seed:
        seed = shader_image.verify_seed(entries, old, seed, pso_seed.read_bounded(args.extra_seed))
    span = entries[index.MEMBER]
    index.inspect(span.path, span.offset, span.size)
    _, objects = index.tables(span)
    metal = PrebakeMetal(args.work / "air")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.out.parent) as tmp:
        tmp = Path(tmp)
        source = prebake_shaders.bridge(args.deps, tmp, tune=False)
        bank = tmp / 'prebake.bin'
        with span.path.open('rb') as stream, ThreadPoolExecutor(args.jobs) as pool:
            def compile_one(record):
                owner, bo, _, size, _, length, _, _, digest, _ = record
                blob = os.pread(stream.fileno(), size, span.offset + bo)
                if index.sha(blob) != digest:
                    raise ValueError("Wrong compressed vertex specialization")
                msl = source(index.unpack_blob(blob), dict(stage='vertex', id=f'{owner:016x}', code=range(length)))
                tuned = uniform_lights(msl)
                return metal.compile(tuned, 'vertex') if tuned != msl else None

            pending = {n: pool.submit(compile_one, obj) for n, obj in enumerate(objects) if obj[6] == 1}

            def compiled(n):
                path = pending[n].result()
                return path.read_bytes() if path else None

            mapping = rebuild(span, bank, compiled)
        if not mapping:
            raise ValueError("No vertex libraries changed")
        if shader_image.image_pins(args.touchnx, args.image) != pins:
            raise ValueError("Input changed during refresh")
        release = tmp / 'paired'
        image = release / 'shaders.img'
        new = shader_image.pack(args.touchnx, args.image, None, image, prebake=bank,
                                requirements=args.requirements)["shader_id"]
        expected = retarget(seed, old, new, mapping)
        if pso_seed.parse(expected, pso_seed.SEED_MAGIC, new):
            (release / (new + ".tsv")).write_bytes(expected)
        actual = shader_image.bundled_seed(args.touchnx, image, new)
        if pso_seed.parse(actual, pso_seed.SEED_MAGIC, new) != pso_seed.parse(expected, pso_seed.SEED_MAGIC, new):
            raise ValueError("Rebuilt PSO list does not match the paired image")
        release.rename(args.out)
        print(f"Refreshed {len(mapping)} vertex libraries. Paired image {new}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('image', 'out', 'deps', 'work', 'requirements', 'touchnx'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--extra-seed', type=Path, help="Additional verified PSO list for the original image")
    parser.add_argument('--jobs', type=int, default=4)
    refresh(parser.parse_args())

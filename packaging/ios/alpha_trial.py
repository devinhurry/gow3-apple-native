# SPDX-License-Identifier: GPL-2.0-or-later
"""Build a local Mac fixed-replay probe from an exact iPhoneOS specialization."""
import argparse
from pathlib import Path
import plistlib
import tempfile

from metal_exports import inspect_library
import prebake_index as index
from prebake_metal import PrebakeMetal
from prebake_shaders import host_reader
import shader_image
from spartan_shaders import (ALPHA_FRAGMENT, ALPHA_SOURCE, ALPHA_MS_SOURCE, gradient_alpha_sampling,
                             hoisted_alpha_sampling, uniform_alpha_sampling)


def restore(span, reader, samples):
    routes, objects = index.tables(span)
    found = []
    with span.path.open("rb") as stream:
        def payload(at, size, digest):
            if at < 0 or not 0 < size <= index.MAX_PAYLOAD or at + size > span.size:
                raise ValueError("Alpha trial payload outside bank")
            stream.seek(span.offset + at)
            data = stream.read(size)
            if len(data) != size or index.sha(data) != digest:
                raise ValueError("Alpha trial payload changed")
            return data

        for program, i, _ in routes:
            if program != ALPHA_FRAGMENT:
                continue
            owner, at, offset, size, length, code_size, stage, _, blob_hash, library_hash = objects[i]
            if stage != (index.SINGLE_FRAGMENT if samples == 1 else index.STAGES.index("fragment")):
                continue
            if not 8 <= code_size <= 65536 or code_size % 4:
                raise ValueError("Unexpected alpha specialization")
            blob = index.unpack_blob(payload(at, size, blob_hash))
            src = reader(blob, dict(id=f"{owner:016x}", stage="fragment", code=range(code_size)))
            if index.sha(src) != ALPHA_MS_SOURCE:
                continue
            if samples == 1:
                src = src.replace(b"texture2d_ms<float> fs_img4", b"texture2d<float, access::read> fs_img4")
                src = src.replace(b"gl_SampleID % uint(fs_img4.get_num_samples())", b"0u")
            if index.sha(src) == (ALPHA_SOURCE if samples == 1 else ALPHA_MS_SOURCE):
                found.append((src, payload(offset, length, library_hash)))
    if not found:
        raise ValueError("Missing audited alpha source")
    return found


def build(span, reader, metal, samples=1):
    if samples not in (1, 2):
        raise ValueError("Expected one or two samples")
    candidates = restore(span, reader, samples)
    source = candidates[0][0]
    original = metal.compile(source, "fragment").read_bytes()
    if (source, original) not in candidates:
        raise ValueError("Rebuilt original does not match a paired library")
    layout = inspect_library(original, with_access=True)
    receipt = dict(samples=samples, original=index.sha(original), source=index.sha(source))
    for name, rewrite in (("gradient", gradient_alpha_sampling), ("uniform", uniform_alpha_sampling),
                          ("hoist", hoisted_alpha_sampling)):
        variant = rewrite(source)
        data = metal.compile(variant, "fragment").read_bytes()
        if inspect_library(data, with_access=True) != layout:
            raise ValueError("Alpha trial changed fragment bindings")
        receipt[name] = data
        receipt[name + "Digest"] = index.sha(data)
        receipt[name + "Source"] = index.sha(variant)
    if len({receipt[k] for k in ("original", "uniformDigest", "gradientDigest", "hoistDigest")}) != 4:
        raise ValueError("Expected four distinct alpha variants")
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=int, choices=(1, 2), default=1)
    for arg in ("image", "touchnx", "deps", "cache", "output"):
        parser.add_argument("--" + arg, type=Path, required=True)
    args = parser.parse_args()
    span = shader_image.resources(args.touchnx).dm_entries(args.image)[index.MEMBER]
    with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
        receipt = build(span, host_reader(args.deps, Path(work)), PrebakeMetal(args.cache), args.samples)
    with args.output.open("xb") as dest:
        plistlib.dump(receipt, dest, fmt=plistlib.FMT_BINARY)
    for key, value in receipt.items():
        if isinstance(value, bytes) and len(value) == 32:
            print(key, value.hex())


if __name__ == "__main__":
    main()

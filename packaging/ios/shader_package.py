# SPDX-License-Identifier: GPL-2.0-or-later
"""Inspect the paired iPhone executable and shader image for coverage."""
import hashlib
import json
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import zipfile

import prebake_index

from build import SHADERS, check_target, pin
from metal_exports import inspect_library
from shader_image import read_native

PREFIX = "Payload/GOW3.app/"
NAME = re.compile(r"g3_([0-9a-f]{16})_(0|[1-9][0-9]*)")
STAGES = {"vert": "vertex", "frag": "fragment", "comp": "compute"}
LIMITS = {"library": 256 << 20, "display": 2 << 20, "programs": 64 << 20, "meta": 8 << 20}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def reject_embedded(binary, names=()):
    """Reject the old embedded supplement and loose shader inputs in an IPA."""
    for name in names:
        normalized = str(name).replace("\\", "/").lower()
        if (normalized.rsplit("/", 1)[-1] in ("native.plist", "prebake.bin") or
                normalized.endswith((".metallib", ".air", ".metal", ".spv", ".g3l", ".g3v", ".recipe", ".img", ".gcns", ".gcn"))):
            raise ValueError("Shader data must be in shaders.img: " + str(name))
    headers = subprocess.check_output(["xcrun", "otool", "-l", binary], text=True)
    if re.search(r"(?m)^[ \t]*sectname[ \t]+__g3metal[ \t]*$", headers):
        raise ValueError("Embedded __g3metal shader section in executable")


def archive(ipa):
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(ipa) as z:
        if len(z.namelist()) != len(set(z.namelist())):
            raise ValueError("Duplicate IPA member")
        info = plistlib.loads(z.read(PREFIX+"Info.plist"))
        pair = z.read(PREFIX+"Game/Pair.plist")
        pins = plistlib.loads(pair)
        if info["CFBundleExecutable"] != "GOW3" or pins.get("play") is not True:
            raise ValueError("Expected an iPhone play IPA")
        binary = Path(tmp)/"GOW3"
        executable = z.read(PREFIX+"GOW3")
        diagnostic = b"G3_IOS_FIRST_BATTLE_DIAGNOSTIC_V1" in executable
        binary.write_bytes(executable)
        del executable
        reject_embedded(binary, z.namelist())
        check_target(binary)
        symbols = subprocess.check_output(["xcrun", "nm", "-U", binary], text=True)
        linked = {line.split(maxsplit=2)[-1] for line in symbols.splitlines() if line.strip()}
        first_use = {"_g3LiveResolve", "_gcn_compile", "_gcn_shader_is_compatible",
                     "-[G3Screen liveStage:vertex:draw:token:error:]"}.issubset(linked)
        return pins, dict(build=info["CFBundleVersion"], diagnostic=diagnostic,
                          indexed_first_use_linked=first_use, pair=digest(pair),
                          prebake_linked=first_use and {"_g3LivePrebake", "_gcn_shader_deserialize"}.issubset(linked))


def inspect(ipa, image, touchnx):
    sys.path.insert(0, str(touchnx.resolve()))
    from tools.resource_files import dm_entries
    pins, identity = archive(ipa)
    if pin(image) != pins["shaders"]:
        raise ValueError("shaders.img index or size does not match Pair.plist")
    packed = read_native(touchnx, image, pins)
    extra = plistlib.loads(packed)
    if not isinstance(extra, dict):
        raise ValueError("Invalid native supplement")
    identity["native"] = digest(packed)
    identity["shader_id"] = pins["shader_id"]
    identity["seed_fingerprint"] = pins["seed_fingerprint"]
    graphics = dm_entries(image)

    def read(name, limit):
        span = graphics["graphics/"+name]
        if not 0 < span.size <= limit:
            raise ValueError("Invalid size of "+name)
        return b"".join(span.chunks())

    blobs = {}
    for key, name in SHADERS.items():
        blobs[key] = data = read(name, LIMITS[key])
        identity[key] = digest(data)
        if pins[key] != bytes.fromhex(identity[key]):
            raise ValueError(name+" differs from Pair.plist")
    meta = json.loads(blobs["meta"])
    if (meta.get("target") != "iphoneos" or meta.get("title") != "CUSA01740" or
            meta.get("minimum_os") != "26.0" or meta.get("metal") != "4.0" or meta["deferred"] or
            meta["sha256"] != identity["library"] or meta["display_sha256"] != identity["display"]):
        raise ValueError("Unexpected guest target, version or library digest")
    programs, recipes, catalog = {}, {}, {}
    for row in meta["programs"]:
        name = row["function"]
        if name in programs or not NAME.fullmatch(name):
            raise ValueError("Duplicate or invalid guest function "+name)
        programs[name] = row
        key = "ShaderCatalog/"+name[3:]+".recipe"
        if "graphics/"+key in graphics:
            recipes[name] = read(key, 16384)
    for line in blobs["programs"].decode().splitlines():
        key, offset, size, stage, sha, path = line.split("\t")
        if key in catalog:
            raise ValueError("Duplicate catalog ID "+key)
        catalog[key] = (int(stage), sha, path, int(offset), int(size))
    if not programs or not catalog:
        raise ValueError("Empty guest program list or catalog")
    for key in ("variants", "layouts", "fetches"):
        if not isinstance(extra.get(key, {}), dict):
            raise ValueError("Invalid supplement "+key)
    identity["supplement"] = digest(extra["library"])
    with image.open("rb") as stream:
        identity["image"] = hashlib.file_digest(stream, "sha256").hexdigest()
    if bytes.fromhex(identity["image"]) != pins["shader_image_sha256"]:
        raise ValueError("shaders.img changed during inspection")
    banks = {"guest": inspect_library(blobs["library"]), "supplement": inspect_library(extra["library"]),
             "display": inspect_library(blobs["display"])}
    prebake = None
    span = graphics.get(prebake_index.MEMBER)
    if span:
        if not identity["prebake_linked"]:
            raise ValueError("Precompiled shader index has no runtime loader")
        prebake = prebake_index.inspect(image, span.offset, span.size, reflect=True)
    return dict(prebake=prebake, identity=identity, banks=banks, programs=programs, recipes=recipes, catalog=catalog,
                layouts=extra["layouts"], variants=extra["variants"], fetches=extra.get("fetches", {}),
                compiled=extra.get("compiled"))

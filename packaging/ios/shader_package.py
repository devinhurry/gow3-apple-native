# SPDX-License-Identifier: GPL-2.0-or-later
"""Inspect the two artifacts that supply functions to the iPhone renderer."""
import hashlib
import json
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import zipfile

from build import SHADERS, check_target, pin
from metal_exports import inspect_library

PREFIX = "Payload/GOW3.app/"
NAME = re.compile(r"g3_([0-9a-f]{16})_(0|[1-9][0-9]*)")
STAGES = {"vert": "vertex", "frag": "fragment", "comp": "compute"}
LIMITS = {"library": 256 << 20, "display": 2 << 20, "programs": 64 << 20, "meta": 8 << 20}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def section(binary):
    """Use the linked bytes at getsectiondata's location, never the work plist."""
    check_target(binary)
    headers = subprocess.check_output(["xcrun", "otool", "-l", binary], text=True)
    sections = re.findall(r"\bsectname __g3metal\s+segname __TEXT\s+addr 0x[0-9a-f]+"
                          r"\s+size (0x[0-9a-f]+)\s+offset (\d+)", headers)
    if len(sections) != 1:
        raise ValueError("Missing or ambiguous __TEXT,__g3metal section")
    length, offset = int(sections[0][0], 16), int(sections[0][1])
    if not 0 < length <= 512 << 20 or offset+length > binary.stat().st_size:
        raise ValueError("Invalid supplement extent")
    with binary.open("rb") as stream:
        stream.seek(offset)
        return stream.read(length)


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
        packed = section(binary)
        symbols = subprocess.check_output(["xcrun", "nm", "-U", binary], text=True)
        linked = {line.split(maxsplit=2)[-1] for line in symbols.splitlines() if line.strip()}
        first_use = {"_g3LiveResolve", "_gcn_compile", "_gcn_shader_is_compatible",
                     "-[G3Screen liveStage:vertex:draw:token:error:]"}.issubset(linked)
        return pins, plistlib.loads(packed), dict(build=info["CFBundleVersion"], diagnostic=diagnostic,
                                                  indexed_first_use_linked=first_use,
                                                  pair=digest(pair), section=digest(packed))


def inspect(ipa, image, touchnx):
    sys.path.insert(0, str(touchnx.resolve()))
    from tools.resource_files import dm_entries
    pins, extra, identity = archive(ipa)
    if pin(image) != pins["shaders"]:
        raise ValueError("shaders.img index or size does not match Pair.plist")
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
    banks = {"guest": inspect_library(blobs["library"]), "supplement": inspect_library(extra["library"]),
             "display": inspect_library(blobs["display"])}
    return dict(identity=identity, banks=banks, programs=programs, recipes=recipes, catalog=catalog,
                layouts=extra["layouts"], variants=extra["variants"], fetches=extra.get("fetches", {}),
                compiled=extra.get("compiled"))

# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the statically provable, resource-free GNM vertex subset offline.

The program and both linked headers must come from the same verified WAD
technique.  The synthetic descriptors below choose a vertex specialization;
G3V1 retains its class and component selectors so a live draw must match it.
No captured register state or actual guest memory is used.
"""
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

_HERE = Path(__file__).resolve().parent
_ROOT = _HERE.parents[1]
if str(_ROOT / "scripts") not in sys.path:
    sys.path.insert(0, str(_ROOT / "scripts"))

from prepare import parse_self
from shader_requirements import semantics as eboot_semantics
from shader_layout import describe
from shaders import entry_point
from vertex_fetch import descriptor_specialization

_NULL_WORD = 0x77200
_FORMAT_TABLE = 0x3cdac0  # contrato.cpp LoadEboot's 24 GNM vertex formats
_SENTINEL = 255


def build(ps4_root: Path, gcn_build: Path, out: Path) -> Path:
    """Link the host-only adapter against the caller's existing GCN build.

    ``out`` is a directory used only for the resulting host executable.  It
    must not be an in-tree game-data directory.
    """
    ps4_root, gcn_build, out = (Path(path).resolve() for path in (ps4_root, gcn_build, out))
    include = ps4_root / "3rdparty/gcn-recompiler/include"
    library = gcn_build / "libgcn_recompiler.a"
    if not (include / "gcn_recompiler.h").is_file() or not library.is_file():
        raise ValueError("Expected ps4-native-mac and an existing GCN static library")
    clang = shutil.which("clang++")
    if not clang:
        raise ValueError("clang++ is required for the host GCN adapter")
    out.mkdir(parents=True, exist_ok=True)
    target = out / "gcn-static-vertex"
    subprocess.run([clang, "-std=c++20", "-O2", "-I", str(include),
                    str(_HERE / "gcn_static_vertex.cpp"), str(library),
                    "-framework", "Metal", "-framework", "Foundation", "-o", str(target)],
                   check=True, cwd=out)
    return target


def _header(data, vertex):
    if not isinstance(data, bytes):
        raise ValueError("Shader headers must be bytes")
    fixed = 40 if vertex else 60
    if len(data) < fixed or data[12:16] != b"\xff" * 4:
        raise ValueError("Unrecognized linked shader header")
    code_at, = struct.unpack_from("<I", data, 8)
    count = data[3]
    n = fixed + count * 4
    n += data[36] * 4 + data[37] * 2 if vertex else data[56] * 2
    if (n + 3) & ~3 != len(data) or code_at != len(data):
        raise ValueError("Truncated or inconsistent linked shader header")
    return [tuple(data[fixed+i*4:fixed+i*4+4]) for i in range(count)]


def _formats(eboot, semantics):
    if not isinstance(eboot, bytes) or not isinstance(semantics, dict):
        raise ValueError("Expected original executable bytes and the static semantics table")
    # This verifies the supported executable digest as well as the semantic
    # table, instead of borrowing offsets from another game's executable.
    if eboot_semantics(eboot) != semantics:
        raise ValueError("Semantics do not match the supported executable")
    elf, _, segments, _, _ = parse_self(eboot)
    offsets = [p["offset"] + _FORMAT_TABLE - p["vaddr"] for p in segments
               if p["type"] == 1 and p["vaddr"] <= _FORMAT_TABLE and
               _FORMAT_TABLE + 96 <= p["vaddr"] + p["filesz"]]
    if len(offsets) != 1:
        raise ValueError("No unambiguous static vertex format table")
    return struct.unpack_from("<24I", elf, offsets[0])


def _vertex_words(technique, formats):
    try:
        declarations = technique["vertices"]
        if not isinstance(declarations, list):
            raise ValueError
        words = [_NULL_WORD] * 16
        used = set()
        for row in declarations:
            if not isinstance(row, (tuple, list)) or len(row) != 3:
                raise ValueError
            slot, source, encoding = row
            if (any(not isinstance(x, int) or isinstance(x, bool) for x in row) or
                    not 0 <= slot < 16 or not 0 <= source < 2048 or not 0 <= encoding < 512 or
                    slot in used):
                raise ValueError
            kind, components = (encoding >> 2) & 127, (encoding & 3) + 1
            if not 1 <= kind <= 6:
                raise ValueError
            api = formats[(kind - 1) * 4 + components - 1]
            words[slot] = (((api & 15) << 15) | (((api >> 8) & 7) << 12) |
                           ((api >> 12) & 0xfff)) if api else _NULL_WORD
            used.add(slot)
        return words
    except (KeyError, TypeError, ValueError, IndexError):
        raise ValueError("Unsupported or ambiguous technique vertex declaration") from None


def _fetch(header, usage):
    """Port contrato.cpp GenerateFetch; reject features G3L2 cannot express."""
    count = header[36]
    if count > 12:
        raise ValueError("More than twelve vertex attributes")
    if not count:
        if usage:
            raise ValueError("Unsupported user data on attribute-free vertex program")
        return _SENTINEL, _SENTINEL, [], []
    if len(usage) != 2 or {u[0] for u in usage} != {0x12, 0x17}:
        raise ValueError("Only fetch and vertex-table usage is currently provable")
    fetch = next(u for u in usage if u[0] == 0x12)
    table = next(u for u in usage if u[0] == 0x17)
    if fetch[1] or fetch[3] or fetch[2] > 14 or table[1] or table[2] != 2 or table[3] != 16:
        raise ValueError("Unsupported fetch or vertex-table pointer")
    if fetch[2] in (2, 3) or fetch[2] + 1 in (2, 3):
        raise ValueError("Overlapping fetch and vertex-table pointers")
    first = 40 + header[3] * 4
    attrs = [tuple(header[first+i*4:first+i*4+4]) for i in range(count)]
    if any(slot >= 16 or components not in (1, 2, 3, 4) or flags
           for slot, _, components, flags in attrs):
        raise ValueError("Unsupported vertex input semantic")
    rsrc1, rsrc2 = struct.unpack_from("<II", header, 16)
    base = (((rsrc2 >> 1) & 31) + 3) & ~3
    total = (((rsrc1 >> 6) & 15) + 1) * 8
    if base + 4 > total:
        raise ValueError("No allocated SGPRs for the generated fetch shader")
    chunk = max(1, (total - min(base, total)) // 4)
    code = []
    for begin in range(0, count, chunk):
        end = min(count, begin + chunk)
        for k in range(begin, end):
            code.append(0xc0800300 | (base + 4*(k-begin)) << 15 | attrs[k][0]*4)
        code.append(0xbf8c007f)
        for k in range(begin, end):
            code.extend((0xe0002000 | ((attrs[k][2]-1) & 3) << 18,
                         0x80000000 | (base//4 + k-begin) << 16 | attrs[k][1] << 8))
    code.extend((0xbf8c0000, 0xbe802000))
    if len(code) > 256:
        raise ValueError("Generated fetch shader is too long")
    return fetch[2], table[2], attrs, code


def translate(compiler: Path, job: dict, destination: Path) -> tuple[bytes, bytes, bytes | None]:
    """Translate one eligible linked vertex program into SPIR-V, G3L2, G3V1.

    ``destination`` must be empty. The returned specialization is one static
    technique's full-stream variant, not proof of coverage for every mesh.
    Unsupported jobs raise ValueError, with compiler diagnostics when useful.
    """
    if not isinstance(job, dict) or not re.fullmatch(r"[0-9a-f]{16}", str(job.get("id", ""))):
        raise ValueError("Expected a 16-digit lower-case shader id")
    ident = job["id"]
    if ident == "0000000000000000" or job.get("stage") != "vertex":
        raise ValueError("Expected a nonzero vertex shader id")
    technique = job.get("technique")
    if not isinstance(technique, dict) or technique.get("vertex") != ident:
        raise ValueError("Technique does not name this vertex shader")
    header, pixel, code = (job.get(x) for x in ("vs_header", "ps_header", "code"))
    usage = _header(header, True)
    _header(pixel, False)
    if (not isinstance(code, bytes) or not 8 <= len(code) <= 65536 or len(code) % 4 or
            struct.unpack_from("<I", code)[0] != 0xbeeb03ff or
            (struct.unpack_from("<I", code, 4)[0] + 1) * 8 < len(code) or
            b"\x00\x00\x81\xbf" not in code):
        raise ValueError("Invalid or incomplete vertex bytecode")
    # The ID is stored in the OrbShdr footer, which this API deliberately does
    # not accept. Require the caller's validated requirements record to pin
    # both the code and its register/usage ABI before assigning that ID.
    for field, data in (("code_sha256", code), ("abi_sha256", header[16:])):
        expected = job.get(field)
        if (not isinstance(expected, str) or not re.fullmatch(r"[0-9a-f]{64}", expected) or
                hashlib.sha256(data).hexdigest() != expected):
            raise ValueError("Shader bytes disagree with required " + field)
    # POS1..3 depend on draw-time VS output control, which is not in a WAD
    # header. Scanning all words is intentionally conservative: a literal
    # resembling such an export can only reject, never authorize a shader.
    for word, in struct.iter_unpack("<I", code):
        if word & 0xfc000000 == 0xf8000000 and 13 <= (word >> 4) & 63 <= 15:
            raise ValueError("Additional position exports require draw-time output control")
    # Reject dynamic fetch layouts before reopening the executable's format
    # table. A full static batch can contain tens of thousands of these.
    fetch_reg, table_reg, declared, fetch_code = _fetch(header, usage)
    formats = _formats(job.get("eboot"), job.get("semantics"))
    words = _vertex_words(technique, formats)
    destination = Path(destination)
    if not destination.is_dir() or any(destination.iterdir()):
        raise ValueError("Destination must be an empty existing directory")
    compiler = Path(compiler).resolve(strict=True)
    rsrc1, rsrc2 = struct.unpack_from("<II", header, 16)
    params = struct.pack("<4sIQ6I16I", b"G3SV", 1, int(ident, 16), rsrc1, rsrc2,
                         fetch_reg, table_reg, len(declared), len(fetch_code), *words)
    params += struct.pack("<" + "I" * len(fetch_code), *fetch_code)
    (destination / "job.bin").write_bytes(params)
    (destination / "code.bin").write_bytes(code)
    output, attributes = destination / "program.spv", destination / "attributes.txt"
    result = subprocess.run([str(compiler), str((destination / "job.bin").resolve()),
                             str((destination / "code.bin").resolve()), str(output.resolve()),
                             str(attributes.resolve())], capture_output=True, text=True,
                            cwd=destination)
    if result.returncode:
        raise ValueError("Vertex translation failed: " + result.stderr.strip()[-1200:])
    try:
        rows = [tuple(map(int, line.split())) for line in attributes.read_text().splitlines()]
    except (OSError, ValueError):
        raise ValueError("Compiler returned invalid attribute metadata") from None
    if len(rows) != len(declared):
        raise ValueError("Compiler returned a different attribute count")
    packed, fetch = bytearray(), bytearray(b"G3V1" + bytes([len(rows)]))
    classes = bytearray()
    for i, (row, decl) in enumerate(zip(rows, declared)):
        slot, dest, components, _ = decl
        if row != (i, dest, components, table_reg, slot*4):
            raise ValueError("Compiler fetch layout differs from the linked header")
        cls, selectors = descriptor_specialization(words[slot])
        packed.extend(bytes((*row, 0, 0, 0, 0)))
        classes.append(cls)
        fetch.extend(struct.pack("<IBBBBB", 0, cls, *selectors))
    layout = struct.pack("<4sQBBBB", b"G3L2", int(ident, 16), 16, 0, 0, len(rows)) + packed + classes
    fetch = bytes(fetch) if rows else None
    program = output.read_bytes()
    if entry_point(program)[0] != "vert":
        raise ValueError("Compiler did not emit a vertex program")
    describe("g3_" + ident + "_0", "vertex", layout, fetch)
    return program, layout, fetch

# SPDX-License-Identifier: GPL-2.0-or-later
"""Capture-free GCN fragment translation for a provable depth-only subset.

Resource-using, color-exporting, interpolated and sample-dependent programs
need additional draw state; they are rejected instead of being guessed.
"""
from pathlib import Path
import re
import shutil
import struct
import subprocess


class Unsupported(ValueError):
    """The original records do not prove the inputs needed for translation."""


def build(ps4_root: Path, gcn_build: Path, out: Path) -> Path:
    """Build the small host adapter against an existing PS4 Native GCN archive."""
    ps4_root, gcn_build, out = map(Path, (ps4_root, gcn_build, out))
    include = ps4_root / '3rdparty/gcn-recompiler/include'
    library = gcn_build / 'libgcn_recompiler.a'
    source = Path(__file__).with_name('gcn_static_fragment.cpp')
    compiler = shutil.which('clang++')
    if not compiler or not (include / 'gcn_recompiler.h').is_file() or not library.is_file():
        raise ValueError('Missing clang++, GCN headers, or the existing GCN archive')
    out.mkdir(parents=True, exist_ok=True)
    executable = out / 'g3-static-fragment'
    subprocess.run([compiler, '-std=c++20', '-O2', '-I' + str(include), str(source),
                    str(library), '-o', str(executable)], check=True)
    return executable


def _header(data, stage):
    if not isinstance(data, bytes):
        raise Unsupported('stage header must be bytes')
    fixed = 60 if stage == 'fragment' else 40
    if len(data) < fixed or len(data) > 4096:
        raise Unsupported('invalid linked stage header')
    code_offset, marker = struct.unpack_from('<II', data, 8)
    count = data[3]
    length = fixed + count * 4
    length += data[56] * 2 if stage == 'fragment' else data[36] * 4 + data[37] * 2
    if code_offset != len(data) or marker != 0xffffffff or (length + 3) & ~3 != len(data):
        raise Unsupported('invalid linked stage header bounds')
    return count


def _depth_only_spirv(data):
    """Require exactly one depth output and no inputs or external resources."""
    if len(data) < 20 or len(data) % 4:
        raise Unsupported('invalid SPIR-V length')
    words = struct.unpack('<' + 'I' * (len(data) // 4), data)
    if words[0] != 0x07230203:
        raise Unsupported('invalid SPIR-V magic')
    decorations, variables, function_operands = {}, [], []
    fragment = False
    in_function = False
    at = 5
    while at < len(words):
        opword = words[at]
        count, opcode = opword >> 16, opword & 0xffff
        if not count or at + count > len(words):
            raise Unsupported('invalid SPIR-V instruction')
        operands = words[at + 1:at + count]
        if opcode == 1:  # OpUndef; unresolved values cannot be specialized safely.
            raise Unsupported('SPIR-V contains an undefined value')
        if opcode == 54:  # OpFunction
            in_function = True
        if in_function:
            function_operands.extend(operands)
        if opcode == 56:  # OpFunctionEnd
            in_function = False
        if opcode == 15 and len(operands) >= 2 and operands[0] == 4:
            fragment = True
        elif opcode == 71 and len(operands) >= 3:
            decorations.setdefault(operands[0], []).append((operands[1], operands[2]))
        elif opcode == 59 and len(operands) >= 3:
            variables.append((operands[1], operands[2]))
        at += count
    # The upstream compiler emits a universal push-constant block even when
    # unused. Permit it only if its variable ID never occurs in any function.
    if (not fragment or
            any(storage in (0, 1, 2, 4, 12, 5349) for _, storage in variables) or
            any(storage == 9 and ident in function_operands for ident, storage in variables)):
        raise Unsupported('SPIR-V uses dynamic inputs or resources')
    outputs = [ident for ident, storage in variables if storage == 3]
    if len(outputs) != 1 or (11, 22) not in decorations.get(outputs[0], []):
        raise Unsupported('SPIR-V is not a single depth output')


def translate(compiler: Path, job: dict, destination: Path) -> tuple[bytes, bytes]:
    """Translate a validated linked record; return SPIR-V and its G3P2 layout.

    The caller must supply the VS and PS headers, code and technique from the
    same verified WAD record. A code-less footer is deliberately not inferred.
    """
    ident = job.get('id')
    technique = job.get('technique')
    if (job.get('stage') != 'fragment' or not isinstance(ident, str) or
            not re.fullmatch('[0-9a-f]{16}', ident) or int(ident, 16) == 0 or
            not isinstance(technique, dict) or technique.get('fragment') != ident or
            not isinstance(technique.get('vertex'), str) or
            not re.fullmatch('[0-9a-f]{16}', technique['vertex'])):
        raise Unsupported('missing or inconsistent linked technique')
    if not isinstance(job.get('semantics'), dict):
        raise Unsupported('missing verified texture semantics')
    _header(job.get('vs_header'), 'vertex')
    ps = job.get('ps_header')
    if _header(ps, 'fragment') or ps[56]:
        raise Unsupported('resource or interpolant metadata requires draw state')
    code = job.get('code')
    if not isinstance(code, bytes) or len(code) < 12 or len(code) > 65536 or len(code) % 4:
        raise Unsupported('invalid GCN code')
    token, distance = struct.unpack_from('<II', code)
    if (token != 0xbeeb03ff or struct.unpack_from('<I', code, len(code)-4)[0] != 0xbf810000 or
            not len(code) <= (distance+1)*8 <= 65536):
        raise Unsupported('invalid GCN code bounds')
    # A non-barycentric Metal profile does not materialize barycentric VGPRs.
    # Merely observing no SPIR-V input therefore cannot prove they were unused:
    # upstream optimization can discard undefined values. Until the upstream
    # decoder exposes def-use information, accept only the independently
    # checkable no-input form: one inline-constant move to v0, depth export of
    # v0, and end. The GCN compiler still translates the original instructions.
    if len(code) != 24:
        raise Unsupported('GCN register inputs cannot be proved independent')
    _, _, move, export, sources, end = struct.unpack('<6I', code)
    if (move & ~0x1ff != 0x7e000200 or
            (move & 0x1ff) not in (128, 240, 241, 242, 243, 244, 245, 246, 247) or
            export != 0xf8001881 or sources != 0 or end != 0xbf810000):
        raise Unsupported('GCN register inputs cannot be proved independent')
    regs = struct.unpack_from('<10I', ps, 16)
    ena, addr, depth = regs[4], regs[5], regs[8]
    if (regs[2] != 1 or regs[3] != 0 or regs[6] & 63 or not depth & 1 or
            depth & ((1 << 1) | (1 << 2) | (1 << 7) | (1 << 8)) or
            ena & addr & (1 << 14)):
        raise Unsupported('unproved color, depth, interpolant, or sample state')
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    if any(destination.iterdir()):
        raise ValueError('translation destination must be empty')
    ps_path, code_path, output = (destination / name for name in ('ps.header', 'code.bin', 'out.spv'))
    ps_path.write_bytes(ps)
    code_path.write_bytes(code)
    try:
        result = subprocess.run([str(compiler), str(ps_path), str(code_path), ident, str(output)],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise Unsupported('GCN translation could not complete') from error
    if result.returncode:
        raise Unsupported(result.stderr.decode('utf-8', 'replace').strip() or 'GCN translation failed')
    spirv = output.read_bytes()
    _depth_only_spirv(spirv)
    return spirv, struct.pack('<4sQBBBB', b'G3P2', int(ident, 16), 16, 0, 0, 0)

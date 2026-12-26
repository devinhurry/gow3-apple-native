# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional, structural SPIRV-Cross passes. No digest-specific IR IDs."""
from collections import defaultdict
import os
import re

MATRICES = {"d0b03eeba10c6e6b", "d5294e7831e9cdf7"}
PARTICLES = {"6641f8bcef756550", "c0fc9fb7dde36e11", "6bb8b90042c89056"}
FILTER = "107d87f9d56574cf"
PASSES = {"matrix": MATRICES, "cse": MATRICES, "filter": {FILTER}, "alpha": PARTICLES}


def enabled():
    # A supplied list replaces the default. An empty list disables all passes.
    value = os.environ.get("G3_OFFLINE_TUNE", "alpha")
    result = set(value.split(",")) if value else set()
    if result - PASSES.keys() or (value and len(result) != len(value.split(','))):
        raise ValueError("Unknown or repeated G3_OFFLINE_TUNE pass")
    return sorted(result)


def lane(n):
    # A clamped addition gives UINT_MAX on wrap. Each separate scalar
    # also returns zero outside the reflected byte count.
    advance = "" if not n else rf"""    uint (?P<a{n}>_\d+) = (?P=i0) \+ {n}u;
    uint (?P<i{n}>_\d+) = \((?P=a{n}) < (?P=i0)\) \? 4294967295u : (?P=a{n});
"""
    idx = rf"(?P=i{n})" if n else r"(?P<i0>_\d+)"
    buf = r"(?P=buf)" if n else r"(?P<buf>ssbo_\d+)"
    return advance + rf"""    float (?P<t{n}>_\d+);
    if \({idx} < \(\({buf}BufferSize - 0\) / 4\)\)
    \{{
        (?P=t{n}) = (?P=buf)\.data\[(?P=i{n})\];
    \}}
    else
    \{{
        (?P=t{n}) = 0\.0;
    \}}
"""


TRIPLE = re.compile("".join(lane(i) for i in range(3)) +
                    r"    float4 (?P<dst>_\d+) = float4\(float3\((?P=t0), (?P=t1), (?P=t2)\), 0\.0\);")


def matrix(source):
    def load(m):
        b, i, d = m["buf"], m["i0"], m["dst"]
        # packed_float3 has size 12, alignment 4. A short final record
        # keeps the original scalar semantics; never touch a fourth lane.
        size = f"g3_len{d}"
        return f"""    uint {size} = {b}BufferSize / 4u;
    float4 {d} = float4(0.0);
    if ({i} < {size})
    {{
        if ({size} - {i} >= 3u)
            {d}.xyz = float3(*reinterpret_cast<const device packed_float3*>(&{b}.data[{i}]));
        else
        {{
            {d}.x = {b}.data[{i}];
            if ({size} - {i} > 1u) {d}.y = {b}.data[{i} + 1u];
        }}
    }}"""
    output, count = TRIPLE.subn(load, source)
    if count != 32:
        raise ValueError(f"Unexpected guarded matrix group count: {count}")
    return output


def cse(source):
    # Only immutable scalar array-index expressions. Their definitions
    # dominate all folded uses. Never memoize loads, calls or FP operations.
    lines = source.splitlines(keepends=True)
    defined = {}
    count = 0
    for i, line in enumerate(lines):
        m = re.fullmatch(r'    uint (_\d+) = (\(?(_\d+) \* 16u(?:\) \+ (?:4|8|12)u)?);\n', line)
        if not m:
            continue
        dest, expression, index = m.groups()
        prior = defined.setdefault(expression, dest)
        if prior != dest:
            if any(len(re.findall(rf'\b{var}\s*=(?!=)', source)) != 1 for var in (index, prior)):
                raise ValueError("Non-SSA matrix index")
            lines[i] = f"    uint {dest} = {prior};\n"
            count += 1
    if not count:
        raise ValueError("No duplicate matrix indices")
    return ''.join(lines)


def split_fma(expr):
    if not expr.startswith('fma(') or not expr.endswith(')'):
        raise ValueError("Missing ordered sum")
    args, level, start = [], 0, 4
    for j in range(start, len(expr)-1):
        if expr[j] == '(':
            level += 1
        elif expr[j] == ')':
            level -= 1
        elif expr[j] == ',' and level == 0:
            args.append(expr[start:j].strip())
            start = j + 1
    if len(args) != 2 or level:
        raise ValueError("Unexpected ordered sum")
    return args[0], args[1], expr[start:-1].strip()


def schedule(source):
    # Split nested ordered sums into single operations at the first
    # available inputs. Preserve the exact FMA tree and all sample sites.
    lines = source.splitlines(keepends=True)
    ready, additions = {}, defaultdict(list)
    serial = 0

    def move(expr):
        nonlocal serial
        if not expr.startswith("fma(1.0, "):
            return expr
        _, left, right = split_fma(expr)
        left = move(left)
        refs = re.findall(r'\b(?:_\d+|g3sum\d+)\b', left + ' ' + right)
        if not refs or ".sample(" in expr or "[" in expr:
            raise ValueError("Unrecognized RGB accumulation")
        at = max(ready[r] for r in refs)
        serial += 1
        var = f"g3sum{serial}"
        ready[var] = at
        additions[at].append(f"    float {var} = fma(1.0, {left}, {right});\n")
        return var

    if source.count(".sample(") != 33:
        raise ValueError("Unexpected filter sample count")
    for i, line in enumerate(lines):
        m = re.fullmatch(r'    (?:float[24]?|bool) (_\d+) = (.*);\n', line)
        if m:
            var, expr = m.groups()
            if expr.startswith('fma(1.0, ') and expr.count('0.04044999') >= 4:
                ready[var] = ready[move(expr)]
                additions[ready[var]].append(f"    float {var} = g3sum{serial};\n")
                lines[i] = ''
            else:
                ready[var] = i
        elif line.startswith("    out.frag_color0.") and " = fma(0.03125, " in line:
            target, rhs = line.rstrip(';\n').split(' = ')
            scale, acc, bias = split_fma(rhs)
            lines[i] = f"    {target} = fma({scale}, {move(acc)}, {bias});\n"
    if serial != 93:
        raise ValueError(f"Unexpected filter chain length: {serial}")
    return ''.join(line + ''.join(additions[i]) for i, line in enumerate(lines))


def early_alpha(source):
    # Use the actual shader's predicate, including its precise comparison.
    # Keep the secondary sample inside the original branch.
    lines = source.splitlines(keepends=True)
    samples = [i for i, line in enumerate(lines) if ".sample(" in line]
    tests = [i for i, line in enumerate(lines) if '    bool ' in line and '-0.00999999' in line]
    if len(samples) not in (1, 2) or len(tests) != 1 or source.count('discard_fragment();') != 1:
        raise ValueError("Missing particle alpha clip")
    end = tests[0]
    predicate = lines[end].split()[1]
    first = samples[0]
    sample = re.fullmatch(r"    float4 (_\d+) = fs_img0\.sample\(.*\);\n", lines[first])
    if not sample or not first < end-1:
        raise ValueError("Unexpected first particle sample")
    alpha = re.fullmatch(r"    float (_\d+) = fma\(1\.0, fma\(in\.fs_in_attr0\.w, " +
                         sample[1] + r"\.w, 0\.0\), in\.fs_in_attr1\.w\);\n", lines[end-1])
    if (not alpha or re.findall(r'\b_\d+\b', lines[end]) != [predicate, alpha[1]] or
            f"    if (!{predicate})\n" not in lines or
            f"    if ({predicate})\n    {{\n        discard_fragment();\n    }}\n" not in source or
            (len(samples) == 2 and samples[1] <= end)):
        raise ValueError("Unrecognized particle clip shape")
    # No material reads are moved. Only the scalar alpha and its test
    # precede the long color conversion. Retain helper invocations.
    clip = lines[end-1:end+1]
    del lines[end-1:end+1]
    lines[first+1:first+1] = clip + [f"    if ({predicate}) {{ discard_fragment(); return out; }}\n"]
    return ''.join(lines).replace(f"    if ({predicate})\n    {{\n        discard_fragment();\n    }}\n", "")


def tune(code, name, options):
    m = re.fullmatch(r'(?:clip_)?g3_([0-9a-f]{16})_[0-9]+', name)
    if not m:
        return code
    for option, operation in [('matrix', matrix), ('cse', cse), ('filter', schedule), ('alpha', early_alpha)]:
        if option in options and m[1] in PASSES[option]:
            code = operation(code.decode()).encode()
    return code

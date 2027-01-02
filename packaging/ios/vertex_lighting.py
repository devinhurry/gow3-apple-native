# SPDX-License-Identifier: GPL-2.0-or-later
"""Read the uniform material parameters and light list through Metal constant memory."""
import re

# Live GCN layout. Slot 1 contains per-vertex bone lookups. Slot 2 sometimes
# also has byte/half aliases, in which case leave that entire argument alone.
_LIGHT = b"ssbo_3"
_PARAM = re.compile(rb"const device (_[0-9]+)& ssbo_([23]) \[\[buffer\(\2\)\]\]")
_FALLOFF = re.compile(
    rb"^(            float (_\d+) = ([1-9]\.\d+) \* fast::clamp\([^;\n]+, 0\.0, 1\.0\);\n"
    rb"            uint (_\d+) = as_type<uint>\(\2\);\n)"
    rb"            float (_\d+) = (1\.0 \+ cos\(6\.283185482025146484375 \* "
    rb"as_type<float>\(\(2147483648u & \4\) \| as_type<uint>\(fract\(abs\(\(\(\4 & "
    rb"2147483647u\) == 0u\) \? 0\.0 : \(0\.15915493667125701904296875 \* \2\)\)\)\)\)\));", re.M)


def _constant_endpoint(match):
    # Substitute the exact positive clamp endpoint in BOTH the floating
    # argument and its bit representation. Keep the original phase wrap
    # and cos, including for coefficients whose endpoint is not zero.
    prefix, angle, limit, bits, term, expression = match.groups()
    endpoint = re.sub(rb"\b" + bits + rb"\b", b"as_type<uint>(" + limit + b")", expression)
    endpoint = re.sub(rb"\b" + angle + rb"\b", limit, endpoint)
    return (prefix + b"            float " + term + b";\n"
            b"            if (" + angle + b" == " + limit + b") { " + term + b" = " + endpoint + b"; }\n"
            b"            else { " + term + b" = " + expression + b"; }\n")


def uniform_lights(msl):
    if not msl.startswith(b"#include") or msl.count(b"vertex g3_live_out g3_live(") != 1:
        return msl
    prefix, *loops = msl.split(b"    for (;;)\n")
    if len(loops) != 5 or prefix.count(_LIGHT) != 1:
        return msl
    # The five light loops read different fields of the same 48-byte record.
    # Keep the original dynamic lengths, zero guards and index arithmetic.
    for loop, words in zip(loops, (8, 5, 11, 8, 8)):
        if (loop.count(b" * 48u;") != 1 or loop.count(_LIGHT) != words or
                loop.count(b"ssbo_3.data[") != words):
            return msl
    bindings = list(_PARAM.finditer(prefix))
    if [m[2] for m in bindings] not in ([b'2', b'3'], [b'3']):
        return msl
    for m in bindings:
        if b"struct " + m[1] + b"\n{\n    uint data[1];\n};" not in prefix:
            return msl
    params = _PARAM.sub(rb"constant \1& ssbo_\2 [[buffer(\2)]]", prefix)
    tuned = []
    for loop in loops:
        result, count = _FALLOFF.subn(_constant_endpoint, loop)
        if count != 1 or result == loop:
            return params + msl[len(prefix):]
        tuned.append(b"    for (;;)\n" + result)
    return params + b"".join(tuned)


# SHA-256 of the full prebake index in the original cecd1c release. It
# identifies the actual Metal library table even if the image is renamed.
UNTUNED_RELEASE_INDEX = bytes.fromhex("14e18b512955ec61144980996a13dcddd730b1b62bd6dea219c4d848382aee2b")


def release_warning(pins):
    if pins.get("graphics_integrity", {}).get("prebake_index") == UNTUNED_RELEASE_INDEX:
        return ("This Play package still uses the original cecd1c vertex libraries. "
                "Run refresh_lights.py with the paired IPA and rebuild with the new image.")
    return None

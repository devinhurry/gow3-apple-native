# SPDX-License-Identifier: GPL-2.0-or-later
"""Private Play link helper; keep every AOT direct call/data relocation in its profile."""
import os
from pathlib import Path
import re
import subprocess

KNOWN=re.compile(r"_(?:[fd]_[0-9a-f]+|bb_recomp_init|rc)\Z")
PROFILES=(720,540)


def symbols(objects, *, defined):
    command=["xcrun","nm","-j","-g","-U" if defined else "-u",*map(str,objects)]
    out=subprocess.check_output(command,text=True)
    return {line for line in out.splitlines() if line.startswith("_")}


def audit_kinds(objects):
    line_re=re.compile(r"^[0-9a-fA-F]+\s+([TCDS])\s+(_[A-Za-z0-9_]+)$")
    raw=subprocess.check_output(["xcrun","nm","-g","-U",*map(str,objects)],text=True)
    seen=set()
    for line in raw.splitlines():
        if not line or line.endswith(":"):
            continue
        m=line_re.fullmatch(line)
        if not m or m[2] in seen:
            raise ValueError("Duplicate, weak or unexpected AOT definition")
        seen.add(m[2])
    return seen


def mapping(defined, profile):
    if profile not in PROFILES or not {"_bb_recomp_init","_rc"}<=defined or any(not KNOWN.fullmatch(s) for s in defined):
        raise ValueError("Unknown AOT symbol set or internal profile")
    return {name:f"_g3_{profile}{name}" for name in sorted(defined)}


def namespace(objects, output, profile, tool=None):
    names=mapping(audit_kinds(objects),profile)
    hostImports=symbols(objects,defined=False)-names.keys()
    output.mkdir(parents=True,exist_ok=True)
    rename=output/"symbols.txt"
    rename.write_text("".join(f"{a} {b}\n" for a,b in names.items()))
    tool=tool or os.environ.get("G3_LLVM_OBJCOPY") or "/opt/homebrew/opt/llvm/bin/llvm-objcopy"
    files=[]
    for obj in objects:
        target=output/obj.name
        subprocess.run([tool,"--redefine-syms",str(rename),str(obj),str(target)],check=True)
        files.append(target)
    renamed=set(names.values())
    if audit_kinds(files)!=renamed:
        raise ValueError("Namespace definition audit mismatch")
    unresolved=symbols(files,defined=False)
    if unresolved-renamed!=hostImports:
        raise ValueError("Host ABI dependency changed during AOT namespace")
    prefix=f"_g3_{profile}_"
    if any(KNOWN.fullmatch(s) or (s.startswith("_g3_") and
              (not s.startswith(prefix) or s not in renamed)) for s in unresolved):
        raise ValueError("Unnamespaced or cross-profile AOT reference")
    return files

# SPDX-License-Identifier: GPL-2.0-or-later
"""Exact release manifest for the two static CUSA01740 AOT profiles."""
import hashlib
from pathlib import Path
import subprocess

NAMES=("boot-linked.bin","patches.bin","content.bin")
COMMON="60fafb7ce3c56e0d209ad77657f42ace2c2159e06521ae23aa35cfff2de4fb3d"
ROWS={
    "720":{"directory":"Game","width":1280,"height":720,"pitch":1280,"engine":60,
           "boot-linked.bin":"cfe06e28a5822282b2e4b69d1cffc76fde5232339b08fcfcf5965e313b88bbfa",
           "patches.bin":"ed2ac3d9904f8d8b71ac63d568c0fb1775f77976cc80de773798a9dfd5fd1a16","content.bin":COMMON},
    "540":{"directory":"Game540","width":960,"height":540,"pitch":1024,"engine":60,
           "boot-linked.bin":"4f55ba80b4d5db7336dbfef46e4b7e7b47fca00170561691ebb391a1787d3b49",
           "patches.bin":"aa6520437a108f859128c69d41bd10b4d2c81a72b0d19afbcfb5e2c1ea5331d2","content.bin":COMMON},
}
MANIFEST={"schema":1,"default":720,"profiles":ROWS}


def _verify(source,row):
    for name in NAMES:
        with source(name) as stream:
            if hashlib.file_digest(stream,"sha256").hexdigest()!=row[name]:
                raise ValueError("Wrong immutable loader asset: "+row["directory"]+"/"+name)


def verify_profile(directory,mode):
    folder=Path(directory)
    _verify(lambda n:(folder/n).open("rb"),ROWS[str(mode)])


def verify_archive(archive,prefix,pins,*,required=False):
    from pso_seed import bundled_archive
    seed=bundled_archive(archive,prefix,pins)
    names=set(archive.namelist())
    if len(names)!=len(archive.namelist()):
        raise ValueError("Duplicate immutable profile member")
    paired=pins.get("internal_profiles")
    alt={n for n in names if n.startswith(prefix+"Game540/")}
    if paired is None and not required and not alt:
        return False
    if paired!=MANIFEST:
        raise ValueError("Missing or invalid internal profile manifest")
    for row in ROWS.values():
        anchor=prefix+row["directory"]+"/"
        wanted={anchor+n for n in NAMES}
        if row["directory"]=="Game":
            wanted.add(anchor+"Pair.plist")
            if seed: wanted.add(anchor+"pso_manifest.tsv")
        if {n for n in names if n.startswith(anchor)}!=wanted:
            raise ValueError("Unexpected or missing immutable profile file")
        _verify(lambda n:archive.open(anchor+n),row)
    return True


def verify_symbols(binary,paired):
    names=set(subprocess.check_output(["xcrun","nm","-U","-j",binary],text=True).splitlines())
    verify_symbol_names(names,paired)


def verify_symbol_names(names,paired):
    selectors={"_g3_720_bb_recomp_init","_g3_540_bb_recomp_init"}
    if paired:
        if not (selectors|{"_g3BoundInternalHeight","_g3PairedProfileValid"}) <= names or "_bb_recomp_init" in names:
            raise ValueError("Expected two independent sealed AOT entrypoints")
        if any(n=="_rc" or (n.startswith(("_f_","_d_")) and n[3:] and all(c in "0123456789abcdef" for c in n[3:])) for n in names):
            raise ValueError("Unnamespaced AOT in paired binary")
    elif names & selectors:
        raise ValueError("Paired executable missing paired resources")

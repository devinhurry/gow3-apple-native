# SPDX-License-Identifier: GPL-2.0-or-later
"""Exact release manifest for the single CUSA01740 Play image."""
import hashlib
from pathlib import Path
import subprocess

NAMES=("boot-linked.bin","patches.bin","content.bin")
COMMON="60fafb7ce3c56e0d209ad77657f42ace2c2159e06521ae23aa35cfff2de4fb3d"
ROWS={
    "play":{"directory":"Game","width":1280,"height":720,"pitch":1280,"engine":60,
           "boot-linked.bin":"cfe06e28a5822282b2e4b69d1cffc76fde5232339b08fcfcf5965e313b88bbfa",
           "patches.bin":"ed2ac3d9904f8d8b71ac63d568c0fb1775f77976cc80de773798a9dfd5fd1a16","content.bin":COMMON},
}
MANIFEST={"schema":2,"profiles":ROWS}


def _verify(source,row):
    for name in NAMES:
        with source(name) as stream:
            if hashlib.file_digest(stream,"sha256").hexdigest()!=row[name]:
                raise ValueError("Wrong immutable loader asset: "+row["directory"]+"/"+name)


def verify_profile(directory):
    folder=Path(directory)
    _verify(lambda n:(folder/n).open("rb"),ROWS["play"])


def verify_archive(archive,prefix,pins,*,required=False):
    from pso_seed import bundled_archive
    seed=bundled_archive(archive,prefix,pins)
    names=set(archive.namelist())
    if len(names)!=len(archive.namelist()):
        raise ValueError("Duplicate immutable profile member")
    manifest=pins.get("internal_profiles")
    alt={n for n in names if n.startswith(prefix+"Game540/")}
    if alt:
        raise ValueError("Unexpected alternate Play loader assets")
    if manifest is None and not required:
        return False
    if manifest!=MANIFEST:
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


def verify_symbols(binary,release):
    names=set(subprocess.check_output(["xcrun","nm","-U","-j",binary],text=True).splitlines())
    verify_symbol_names(names,release)


def verify_symbol_names(names,release):
    if "_bb_recomp_init" not in names or any(n.endswith("_bb_recomp_init") and n!="_bb_recomp_init" for n in names):
        raise ValueError("Expected exactly one Play AOT entrypoint")
    if release and not {"_g3PlayBoundExtent","_gow3Play_width","_gow3Play_height","_gow3Play_aspectPair",
                        "-[G3Screen applySceneRequest:]","-[G3Screen requestSceneSize:]"} <= names:
        raise ValueError("Missing Play bindings")

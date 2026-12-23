#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare the pinned, local dependencies used by part.py --play on Apple Silicon."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

from aot import SDKS, tool

RELEASE = "https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/"
CODELOAD = "https://codeload.github.com/"
SOURCES = {
    "mvk-ios": (RELEASE + "MoltenVK-ios.tar",
                "b5d947b1660e6e9fed40b9cd2387e160aaab9e80b775c0cef7e14059405178c1"),
    "mvk-macos": (RELEASE + "MoltenVK-macos.tar",
                  "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e"),
    "fmt": (CODELOAD + "fmtlib/fmt/tar.gz/refs/tags/12.0.0",
            "aa3e8fbb6a0066c03454434add1f1fc23299e85758ceec0d7d2d974431481e40"),
    "xxhash": (CODELOAD + "Cyan4973/xxHash/tar.gz/refs/tags/v0.8.3",
               "aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80"),
    "robin": (CODELOAD + "Tessil/robin-map/tar.gz/refs/tags/v1.4.0",
              "7930dbf9634acfc02686d87f615c0f4f33135948130b8922331c16d90a03250c"),
    "vma": (CODELOAD + "GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/tar.gz/refs/tags/v3.3.0",
            "c4f6bbe6b5a45c2eb610ca9d231158e313086d5b1a40c9922cb42b597419b14e"),
    "boost": ("https://github.com/boostorg/boost/releases/download/boost-1.89.0/boost-1.89.0-cmake.tar.xz",
              "67acec02d0d118b5de9eb441f5fb707b3a1cdd884be00ca24b9a73c995511f74"),
    "ffmpeg": (CODELOAD + "FFmpeg/FFmpeg/tar.gz/refs/tags/n7.1.2",
               "8cb1bb8cfa9aeae13279b4da42ae8307ae6777456d4270f2e603c95aa08ca8ef"),
}


def unpack(root, name):
    url, expected = SOURCES[name]
    molten = name.startswith("mvk-")
    archive = root / (url.split("/")[-1] if molten else name + ".tar")
    dest = root / name
    with tempfile.TemporaryDirectory(dir=root) as stage:
        src = archive if archive.is_file() else Path(stage) / archive.name
        if src != archive:
            subprocess.run(["curl", "-fsSL", "--retry", "3", url, "-o", src], check=True)
        with src.open("rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() != expected:
                raise ValueError(f"SHA-256 mismatch for {archive.name}")
        if src != archive:
            src.rename(archive)
        if dest.exists():
            stamp = dest / ".gow3-source"
            if not stamp.is_file() or stamp.read_text() != expected:
                raise ValueError(f"Unrecognized dependency directory {dest}. Use a new --deps directory.")
            return
        temp = Path(stage) / name
        temp.mkdir()
        args = [] if molten else ["--strip-components", "1"]
        subprocess.run(["tar", "-xf", archive, "-C", temp, *args], check=True)
        (temp / ".gow3-source").write_text(expected)
        temp.rename(dest)


def ffmpeg(root, sdk, jobs):
    build = root / ("ff-" + sdk)
    install = build / "dist"
    build.mkdir(exist_ok=True)
    clang = tool(sdk, "-f", "clang")
    sysroot = tool(sdk, "--show-sdk-path")
    target = "-target " + SDKS[sdk]
    cmd = [str(root / "ffmpeg/configure"), "--prefix=" + str(install), "--arch=arm64",
           "--target-os=darwin", "--enable-cross-compile", "--cc=" + clang, "--sysroot=" + sysroot,
           "--extra-cflags=" + target, "--extra-ldflags=" + target,
           "--as=" + clang + " " + target + " -isysroot " + sysroot,
           "--disable-everything", "--disable-autodetect", "--disable-network",
           "--disable-programs", "--disable-doc", "--disable-debug", "--disable-shared",
           "--enable-static", "--disable-avfilter", "--disable-avdevice", "--disable-avformat",
           "--disable-swresample", "--enable-avcodec", "--enable-swscale", "--enable-decoder=h264,png",
           "--enable-encoder=png", "--enable-parser=h264", "--enable-zlib", "--disable-videotoolbox",
           "--disable-audiotoolbox", "--disable-iconv", "--disable-symver"]
    stamp = build / ".gow3-ffmpeg"
    recipe = "\n".join([*cmd, SOURCES["ffmpeg"][1], subprocess.check_output([clang, "--version"], text=True)])
    if not stamp.is_file() or stamp.read_text() != recipe:
        subprocess.run(cmd, cwd=build, check=True)
        stamp.write_text(recipe)
    subprocess.run(["make", "-j", str(jobs), "install"], cwd=build, check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--deps", type=Path, required=True)
    p.add_argument("--host", action="store_true", help="Also prepare the Mac replay target")
    p.add_argument("--jobs", type=int, default=3)
    args = p.parse_args()
    root = args.deps.resolve()
    if args.jobs < 1 or any(c.isspace() for c in str(root)):
        p.error("Use a positive job count and a dependency path without spaces for FFmpeg")
    root.mkdir(parents=True, exist_ok=True)
    for name in SOURCES:
        if name != "mvk-macos" or args.host:
            print("Checking", name, flush=True)
            unpack(root, name)
    ffmpeg(root, "iphoneos", args.jobs)
    if args.host:
        ffmpeg(root, "macosx", args.jobs)
    print("Prepared", root)


if __name__ == "__main__":
    main()

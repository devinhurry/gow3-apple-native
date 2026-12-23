# SPDX-License-Identifier: GPL-2.0-or-later
"""Link the shared command processor and Metal 4 output for the mobile game."""
import hashlib
import re
import subprocess
import sys

from aot import HERE, build_objects, tool
from native import REPO, compiler, runtime


def renderer(resources, work, sdk, deps, jobs):
    dest = work / sdk / "renderer"
    target = "iOS" if sdk == "iphoneos" else "Darwin"
    subprocess.run(["cmake", "-S", REPO / "gpu", "-B", dest, "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_SYSTEM_NAME=" + target,
                    "-DCMAKE_OSX_ARCHITECTURES=arm64", "-DCMAKE_OSX_SYSROOT=" + tool(sdk, "--show-sdk-path"),
                    "-DCMAKE_OSX_DEPLOYMENT_TARGET=26.0", "-DGOW3_LTO=OFF", "-DGOW3_IOS_PLAY=ON",
                    "-DMOBILE_DEPS=" + str(deps), "-DMOBILE_SDK=" + sdk,
                    "-DRECOMP=" + str(resources / "Recompiler"),
                    "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG", "-DCMAKE_OBJCXX_FLAGS_RELEASE=-O2 -DNDEBUG"],
                   check=True)
    subprocess.run(["cmake", "--build", dest, "--target", "gow3_mobile", "--parallel", str(jobs)], check=True)
    return [dest / "libgow3_mobile.a", dest / "third_party/miniz/libminiz.a",
            dest / "third_party/sirit/src/libsirit.a"]


def link(sdk, resources, profile, work, touchnx, jobs, deps):
    device = sdk == "iphoneos"
    platform = "ios" if device else "macos"
    arch = "ios-arm64" if device else "macos-arm64_x86_64"
    ff = deps / ("ff-" + sdk) / "dist"
    molten = deps / ("mvk-" + platform) / "MoltenVK/MoltenVK/static/MoltenVK.xcframework" / arch
    if not (ff / "lib/libavcodec.a").is_file() or not (molten / "libMoltenVK.a").is_file():
        raise ValueError("Prepare the renderer with play_deps.py first")
    libraries = renderer(resources, work, sdk, deps, jobs)
    native = runtime(resources, work, sdk, touchnx, jobs, playback=ff)
    aot = build_objects(profile, resources, work, sdk, jobs)
    frameworks = ["Foundation", "Metal", "MetalKit", "MetalFX", "GameController", "CoreHaptics", "AudioToolbox",
                  "QuartzCore", "CoreGraphics", "IOSurface", "CoreVideo", "CoreFoundation", "CoreMedia"]
    frameworks += ["UIKit", "UniformTypeIdentifiers"] if device else ["AppKit", "IOKit"]
    binary = work / sdk / ("play-linked" if device else "play-test")
    sources = [HERE / "Volumes.m", HERE / "Screen.m", HERE / "Controller.m",
               *([HERE / "App.m", HERE / "TouchPad.m"] if device else [REPO / "tests/ios_play.m"])]
    command = [*compiler(sdk), "-O2", "-DGOW3_IOS_PLAY=1", "-fobjc-arc", "-fblocks", "-I" + str(HERE),
                    "-I" + str(touchnx / "core/resources"), *sources, *native, *aot, *libraries,
                    molten / "libMoltenVK.a", *(ff / "lib" / ("lib" + n + ".a")
                                                for n in ("avcodec", "swscale", "avutil")),
                    *(arg for name in frameworks for arg in ("-framework", name)),
                    "-lc++", "-lcompression", "-lz", "-Wl,-dead_strip", "-o", binary]
    if device:
        command += ["-Wl,-why_live,_dlsym", "-Wl,-no_adhoc_codesign"]
    linked = subprocess.run(command, stderr=subprocess.PIPE, text=True)
    if linked.returncode or not device:
        sys.stderr.write(linked.stderr)
        linked.check_returncode()
    else:
        # MoltenVK's deployment target predates iOS 26. Its availability
        # checks pull in Clang's CoreFoundation lookup. No game object,
        # application source or linked archive may use a dynamic loader.
        paths = re.findall(r"^_dlsym from [^\n]+\n([^\n]+)", linked.stderr, re.M)
        if any(not re.fullmatch(r"\s+__initializeAvailabilityCheck from .*/libclang_rt\.ios\.a"
                                r"\[arm64\]\[\d+\]\(os_version_check\.c\.o\)", p) for p in paths):
            raise ValueError("Unexpected dynamic lookup outside the toolchain availability check")
        for line in linked.stderr.splitlines():
            if "warning:" in line or "error:" in line:
                print(line, file=sys.stderr)
        receipt = binary.with_suffix(".availability")
        receipt.write_text(hashlib.sha256(binary.read_bytes()).hexdigest() if paths else "")
    return binary


def licenses(deps):
    files = [deps / n for n in ("mvk-ios/MoltenVK/LICENSE", "ffmpeg/COPYING.LGPLv2.1",
                                 "boost/LICENSE_1_0.txt", "fmt/LICENSE", "vma/LICENSE.txt",
                                 "xxhash/LICENSE", "robin/LICENSE")]
    for name in ("miniz", "magic_enum", "sirit"):
        files.append(next((REPO / "gpu/third_party" / name).glob("LICENSE*")))
    return files

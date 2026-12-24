# SPDX-License-Identifier: GPL-2.0-or-later
"""Link the native GNM to Metal 4 renderer for the mobile game."""
import json
import os
import subprocess
import sys

from supplement import compile_extra
from play_deps import shader_libraries

from metal_guard import check_graphics
from aot import HERE, build_objects, tool
from native import REPO, compiler, renderer_objects, renderer_sources, runtime


def link(sdk, resources, profile, work, touchnx, jobs, deps, shaders=None):
    device = sdk == "iphoneos"
    ff = deps / ("ff-" + sdk) / "dist"
    if not (ff / "lib/libavcodec.a").is_file():
        raise ValueError("Prepare the video decoder with play_deps.py first")
    cache = os.environ.get("GOW3_IOS_SHADER_CACHE")
    if not cache or not shaders:
        raise ValueError("Play builds need GOW3_IOS_SHADER_CACHE and shaders.img for offline Metal compilation")
    sys.path.insert(0, str(touchnx))
    from tools.resource_files import dm_entries
    meta = dm_entries(shaders)["graphics/guest.json"]
    known = {p["sha256"]: p["function"] for p in json.loads(b"".join(meta.chunks()))["programs"]}
    supplement = compile_extra(work, sdk, jobs, cache, known)
    native = runtime(resources, work, sdk, touchnx, jobs, playback=ff)
    aot = build_objects(profile, resources, work, sdk, jobs, play=True)
    frameworks = ["Foundation", "Metal", "MetalKit", "MetalFX", "GameController", "CoreHaptics", "AudioToolbox",
                  "QuartzCore", "CoreGraphics", "IOSurface", "CoreVideo", "CoreFoundation", "CoreMedia"]
    frameworks += ["UIKit", "UniformTypeIdentifiers"] if device else ["AppKit", "IOKit"]
    binary = work / sdk / ("play-linked" if device else "play-test")
    link_map = binary.with_suffix(".map")
    sources = [*renderer_sources(), *([HERE / "App.m", HERE / "TouchPad.m"] if device else [REPO / "tests/ios_play.m"])]
    flags = ["-O2", "-DGOW3_IOS_PLAY=1", "-DG3_NATIVE_NX_TIMING=1", "-fobjc-arc", "-fblocks", "-I" + str(HERE),
             "-I" + str(touchnx / "core/resources")]
    if device and os.getenv("G3_IOS_FIRST_BATTLE_BUILD")=="1":
        flags.append("-DG3_IOS_FIRST_BATTLE=1")
    objects = renderer_objects(sdk, work/sdk/"play-renderer", flags, sources)
    libraries = shader_libraries(deps, sdk)
    if not all(path.is_file() for path in libraries):
        raise ValueError("Prepare the pinned GCN and SPIRV-Cross libraries with play_deps.py first")
    live_flags = ["-std=c++23", "-O2", "-DGOW3_IOS_PLAY=1", "-I" + str(deps/"ps4-native-mac/3rdparty/gcn-recompiler/include"),
                  "-I" + str(deps/"spirv-cross")]
    objects += renderer_objects(sdk, work/sdk/"play-renderer", live_flags, [HERE/"LiveShader.cpp"])
    command = [*compiler(sdk), "-fobjc-arc", "-fblocks", *objects, *native, *aot, *libraries,
                    *(ff / "lib" / ("lib" + n + ".a")
                                                for n in ("avcodec", "swscale", "avutil")),
                    *(arg for name in frameworks for arg in ("-framework", name)),
                    "-lc++", "-lcompression", "-lz", "-Wl,-dead_strip", "-Xlinker", "-map", "-Xlinker", link_map, "-o", binary]
    command.extend(["-Xlinker", "-sectcreate", "-Xlinker", "__TEXT", "-Xlinker", "__g3metal",
                    "-Xlinker", supplement])
    if device:
        command += ["-Wl,-no_adhoc_codesign"]
    subprocess.run(command, check=True)
    check_graphics(binary, link_map)
    return binary


def licenses(deps):
    gcn = deps / "ps4-native-mac/3rdparty/gcn-recompiler"
    return [deps / "ffmpeg/COPYING.LGPLv2.1", gcn / "LICENSE", deps / "spirv-cross/LICENSE",
            *(gcn / "externals" / path for path in ("boost/LICENSE_1_0.txt", "fmt/LICENSE",
                                                    "magic_enum/LICENSE", "sirit/LICENSE.txt")),
            gcn / "externals/sirit/externals/SPIRV-Headers/LICENSE",
            *sorted((deps/"spirv-cross/LICENSES").glob("*.txt"))]

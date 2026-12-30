# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the same synthetic Metal 4 probes for Apple Silicon and physical iOS devices.

This is a standalone diagnostics executable. It never builds Play, installs
software, signs for a device or opens a game volume or user data directory.
"""
import argparse
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

from test_metal4_planes import ROOT, SHADER

CASES = ("planes", "direct_depth", "store_resolve", "grade", "exposure", "present_ring")
SHADERS = ("DirectDepth", "ShadowResolve", "GradeFetch", "Exposure")
NAME = "MetalProbe"
IOS = ROOT / "packaging/ios"


def build(sdk, destination):
    mobile = sdk == "iphoneos"
    destination.mkdir()  # refuse reused bundles and mismatched SDK products
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        tmp = Path(temp)

        def invoke(*args):
            subprocess.run(["xcrun", "--sdk", sdk, *args], cwd=tmp, check=True, timeout=90,
                           env=dict(os.environ, TMPDIR=temp, CLANG_MODULE_CACHE_PATH=str(tmp/"modules")))

        (tmp / "planes.metal").write_text(SHADER)
        air = []
        for shader in (tmp/"planes.metal", *(IOS/f"{name}.metal" for name in SHADERS)):
            air.append(shader.with_suffix(".air").name)
            flags = [] if shader.parent == tmp else ["-fno-fast-math", "-ffp-contract=off"]
            invoke("metal", "-std=metal4.0", *flags, "-c", shader, "-o", air[-1])
        invoke("metallib", *air, "-o", destination/"planes.metallib")
        target = "arm64-apple-" + ("ios26.0" if mobile else "macos26.0")
        flags = ["-target", target, "-fobjc-arc", "-fblocks", "-Wall", "-Wextra", "-Werror",
                 "-DG3_PLAY_ASPECT=1", "-I", IOS]
        # Exercise the same commit gate as iOS, including inactive rejection.
        if not mobile:
            flags.append("-DG3_MOBILE_TEST")
        objects = []
        for case in CASES:
            objects.append(f"{case}.o")
            invoke("clang", *flags, f"-Dmain=probe_{case}", "-c",
                   ROOT/"tests"/f"metal4_{case}.m", "-o", objects[-1])
        for module in ("MobileLifecycle", "MobileLog"):
            objects.append(f"{module}.o")
            invoke("clang", *flags, "-c", IOS/f"{module}.c", "-o", objects[-1])
        executable = destination/NAME
        invoke("clang", *flags, ROOT/"tests/metal4_probe_suite.m", *objects,
               "-framework", "Metal", "-framework", "Foundation", "-o", executable)
        if mobile:
            info = dict(CFBundleIdentifier="org.gow3apple.diagnostics.metal4",
                        CFBundleExecutable=NAME, CFBundleName=NAME, CFBundlePackageType="APPL",
                        CFBundleShortVersionString="1.0", CFBundleVersion="1",
                        MinimumOSVersion="26.0", UIDeviceFamily=[1, 2],
                        LSRequiresIPhoneOS=True, CFBundleSupportedPlatforms=["iPhoneOS"],
                        UILaunchScreen={})
            (destination/"Info.plist").write_bytes(plistlib.dumps(info))
        else:
            invoke("codesign", "--force", "--sign", "-", executable)
            result = subprocess.run([executable, "--run-metal4-probes"], capture_output=True,
                                    env=dict(os.environ, MTL_DEBUG_LAYER="1"), text=True, timeout=45)
            print(result.stdout, end="")
            if result.returncode or result.stdout.splitlines()[-1:] != [f"Metal 4 probes passed={len(CASES)}"]:
                raise RuntimeError(f"probe failed ({result.returncode}): {result.stderr}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, choices=("iphoneos", "macosx"))
    parser.add_argument("--out", type=Path, required=True, help="New .app path for iOS, new directory for Mac")
    options = parser.parse_args()
    if options.sdk == "iphoneos" and options.out.suffix != ".app":
        parser.error("expected a fresh .app path")
    build(options.sdk, options.out.absolute())

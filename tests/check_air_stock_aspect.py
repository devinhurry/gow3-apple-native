# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the shared iOS and Mac Play geometry without launching the game."""
from pathlib import Path
import subprocess
import tempfile

ios = Path(__file__).resolve().parents[1] / "packaging/ios"
source = r"""
#include <assert.h>
#include "PlayAspect.h"

static void check(unsigned base, double w, double h, unsigned width, unsigned height, unsigned pitch) {
    G3PlayExtent landscape=g3PlayExtent(base,w,h);
    G3PlayExtent portrait=g3PlayExtent(base,h,w);
    assert(landscape.width==width && landscape.height==height);
    assert(portrait.width==width && portrait.height==height);
    assert(g3PlayBaseHeight(width,height)==base);
    assert(g3PlayPitch(width)==pitch);
    assert(g3PlayOutputHeight(width,w,h)==height);
}
int main(void) {
    check(720,4,3,1280,960,1280);
    check(720,16,10,1280,800,1280);
    check(720,16,9,1280,720,1280);
    check(720,19.5,9,1560,720,1664);
    check(720,21,9,1680,720,1792);
    check(540,4,3,960,720,1024);
    check(540,16,9,960,540,1024);
    check(540,21,9,1260,540,1280);
    assert(g3PlayFocalScale(1560,720)==1.21875f);
    assert(g3PlayFocalScale(1280,960)==1.0f);
    assert(g3PlayExtent(720,32,9).width==1680);
    assert(g3PlayExtent(720,1,1).height==960);
    assert(!g3PlayExtent(720,0,9).width && !g3PlayExtent(900,16,9).width);
    assert(!g3PlayBaseHeight(1280,540) && !g3PlayBaseHeight(1282,720));
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = Path(directory) / "aspect"
    subprocess.run(["xcrun", "clang", "-arch", "arm64", "-I", str(ios), "-x", "c",
                    "-", "-o", str(binary)], input=source, text=True, check=True)
    subprocess.run([binary], check=True)

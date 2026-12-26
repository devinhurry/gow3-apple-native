// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include "AdaptiveScene.h"

static G3AdaptiveScene state;
static uint64_t now=1, draws, gpu, invalid;
static bool fastTopStep;

static unsigned frames(unsigned n,unsigned wallUs,unsigned gpuUs) {
    for (unsigned i=0;i<n;i++) {
        now+=wallUs*1000ull;
        gpu+=gpuUs*1000ull;
        g3AdaptiveStep(&state,now,++draws,gpu,invalid,fastTopStep);
    }
    return state.preset;
}

int main(void) {
    G3PlayExtent wide={1560,720}, tablet={1280,960};
    assert(g3SameSize(g3AdaptiveExtent(432,wide),(G3PlayExtent){936,432}));
    assert(g3SameSize(g3AdaptiveExtent(360,tablet),(G3PlayExtent){640,480}));
    assert(g3SameSize(g3AdaptiveExtent(540,wide),(G3PlayExtent){1172,540}));
    assert(!g3ValidScene(g3UnpackScene(G3_SCENE_AUTO60)));
    assert(g3AdaptiveStep(&state,now,draws,gpu,invalid,fastTopStep)==432);
    // A slow CPU alone cannot lower resolution. One GPU spike can't either.
    assert(frames(90,52070,8000)==432);
    assert(frames(1,160000,150000)==432);
    assert(frames(29,16667,10000)==432);
    // Same load as the phone log. No three-second wait to drop one level.
    assert(frames(11,52070,48020)==432);
    assert(frames(1,52070,48020)==360);
    assert(frames(61,60000,42000)==360);
    assert(frames(239,16667,9000)==360);
    assert(frames(1,16667,9000)==432);
    assert(frames(241,16667,9000)==540);
    assert(frames(241,16667,9000)==540);
    // Discard partial windows on pause, missing timestamps and repeat flips.
    assert(frames(6,44000,39000)==540);
    now+=5000000000ull;
    assert(frames(7,44000,39000)==540);
    ++invalid;
    assert(frames(7,44000,39000)==540);
    for (unsigned i=0;i<100;i++) {
        now+=20000000;
        assert(g3AdaptiveStep(&state,now,draws,gpu,invalid,fastTopStep)==540);
    }
    assert(frames(11,44000,39000)==540);
    assert(frames(1,44000,39000)==360);
    // A mixed pair only steps once. Mild pressure still uses long windows.
    assert(frames(482,16667,9000)==540);
    assert(frames(7,44000,39000)==540);
    assert(frames(6,23000,18000)==432);
    assert(frames(60,19000,15000)==432);
    assert(frames(1,19000,15000)==360);
    // Only the Mac top level reacts to two short ~50 FPS GPU bursts.
    assert(frames(482,16667,9000)==540);
    assert(frames(13,20000,14500)==540);
    fastTopStep=true;
    ++invalid;
    assert(frames(13,20000,10000)==540);
    assert(frames(6,20000,14500)==540);
    assert(frames(6,16667,9000)==540);
    assert(frames(11,20000,14500)==540);
    assert(frames(1,20000,14500)==432);
    assert(frames(13,20000,14500)==432);
    return 0;
}

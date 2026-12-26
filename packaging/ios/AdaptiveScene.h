// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "SceneSize.h"

// Distinct from every valid packed extent. A manual request replaces this
// in one store. Only the PM4 producer picks levels or migrates textures.
#define G3_SCENE_AUTO60 UINT64_MAX

typedef struct {
    uint64_t start, last, renders, gpu, invalid;
    uint64_t shortStart, shortRenders, shortGPU;
    unsigned pressure, slow, fast, preset;
} G3AdaptiveScene;

static inline G3PlayExtent g3AdaptiveExtent(unsigned preset,G3PlayExtent guest) {
    return g3PlayExtent(preset,guest.width,guest.height);
}

// Sample completed game draws, independent of HUD, repeat flips and display
// rate. GPU feedback can straddle a window, so require sustained pressure.
// A switch drains outstanding work. Ignore its cost and long loading gaps.
static inline unsigned g3AdaptiveStep(G3AdaptiveScene *s,uint64_t now,uint64_t renders,
                                      uint64_t gpu,uint64_t invalid,bool fastTopStep) {
    const unsigned preset=s->preset ? s->preset : 432;
    if (!s->start || now<=s->last || now-s->last>250000000 || renders<s->shortRenders ||
        invalid!=s->invalid || gpu<s->shortGPU) {
        *s=(G3AdaptiveScene){.start=now,.last=now,.renders=renders,.gpu=gpu,.invalid=invalid,.preset=preset,
                             .shortStart=now,.shortRenders=renders,.shortGPU=gpu};
        return preset;
    }
    s->last=now;
    // At 20 FPS two full windows would keep a heavy scene over budget for
    // three seconds. Require two separate bursts so a lone hitch can't resize.
    const uint64_t n=renders-s->shortRenders;
    if (n>=6) {
        const uint64_t wallNs=(now-s->shortStart)/n, gpuNs=(gpu-s->shortGPU)/n;
        // A light menu can promote the Mac to 540p. At ~50 FPS the first
        // battle already consumes most of the GPU budget, but misses the
        // 22 ms trigger. Recover the launch size without rushing to 360p.
        const bool topHeavy=fastTopStep && preset==540 && wallNs>=19000000 && gpuNs>=14000000;
        const unsigned pressure=wallNs>=33000000 && gpuNs>=25000000 ? 2 :
                                (topHeavy || (wallNs>=22000000 && gpuNs>=17000000)) ? 1 : 0;
        if (pressure && s->pressure && preset>360) {
            // Skip a second drain and texture migration under severe load.
            unsigned next=preset==432 || (pressure==2 && s->pressure==2) ? 360 : 432;
            *s=(G3AdaptiveScene){.preset=next};
            return next;
        }
        if (pressure) s->fast=0;
        s->pressure=pressure;
        s->shortStart=now;
        s->shortRenders=renders;
        s->shortGPU=gpu;
    }
    const uint64_t count=renders-s->renders;
    if (count<30 && now-s->start<2000000000) return preset;
    unsigned next=preset;
    if (count>=12) {
        const uint64_t wallNs=(now-s->start)/count, gpuNs=(gpu-s->gpu)/count;
        // Don't sacrifice resolution for a CPU stall or a paced cutscene.
        s->slow=wallNs>17500000 && gpuNs>14000000 ? (s->slow<2 ? s->slow+1 : 2) : 0;
        // Moving up costs up to 1.57x the pixels. Reserve that headroom.
        s->fast=wallNs<17000000 && gpuNs && gpuNs<9500000 ? (s->fast<8 ? s->fast+1 : 8) : 0;
        if (s->slow>=2 && preset>360) next=preset==540 ? 432 : 360;
        if (s->fast>=8 && preset<540) next=preset==360 ? 432 : 540;
    } else {
        *s=(G3AdaptiveScene){.preset=preset};
        return preset;
    }
    if (next!=preset) *s=(G3AdaptiveScene){.preset=next};
    else { s->start=now; s->renders=renders; s->gpu=gpu; }
    return next;
}

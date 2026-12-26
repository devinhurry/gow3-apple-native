// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "PlayAspect.h"
#include <stdbool.h>
#include <string.h>

// The movie, menu vignette and fades are separate indexed quads.
// Keep the authored 16:9 projection for text and all other UI.
static inline bool g3PlayCoverOverlay(uint64_t vs,uint64_t ps,G3PlayExtent screen,
                                     const void *positions,float vp[6]) {
    const bool movie=vs==UINT64_C(0x389ff359a6600ae9) && ps==UINT64_C(0x389ff35920ae10eb);
    const bool menu=vs==UINT64_C(0x042f13b5d3f8b18c) && ps==UINT64_C(0x042f13b53cf97b6a);
    const bool fade=vs==UINT64_C(0x4aec30af299c282c) && ps==UINT64_C(0x4aec30af92955845);
    const bool reveal=vs==UINT64_C(0x076e84f91d7d292e) && ps==UINT64_C(0x076e84f998e69113);
    if (!movie && !menu && !fade && !reveal) return false;
    if (!g3PlayBaseHeight(screen.width,screen.height) ||
        (screen.width==1280 && screen.height==720) ||
        vp[0]!=vp[1] || vp[2]!=-vp[3] ||
        2*vp[1]!=screen.width || 2*vp[3]!=screen.height) return false;

    // Match the complete canvas, including the small overscan on the masks.
    // Most layers use the 32 x 18 canvas at X=400. The title reveal
    // uses a smaller origin-centered quad with a separate model matrix.
    const float center=reveal ? 0.f : 400.f;
    const float halfWidth=reveal ? 8.6245f : 16.f;
    const float halfHeight=reveal ? 4.8513f : 9.f;
    for (unsigned i=0;i<4;i++) {
        float xy[2];
        memcpy(xy,(const uint8_t *)positions+20*i,sizeof(xy));
        float x=center+((i==1 || i==2) ? halfWidth : -halfWidth);
        float y=(i&1) ? halfHeight : -halfHeight;
        if (!(fabsf(xy[0]-x)<0.05f && fabsf(xy[1]-y)<0.03f)) return false;
    }
    // Scale around the viewport center before logical -> physical mapping.
    // The original scissor crops the excess without changing the UVs.
    float scale=fmaxf(screen.width/1280.f,screen.height/720.f);
    vp[0]*=scale;
    vp[2]*=scale;
    return true;
}

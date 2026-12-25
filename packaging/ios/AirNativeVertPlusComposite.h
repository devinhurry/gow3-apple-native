// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <math.h>

typedef struct {
    unsigned width,height,source_width,source_height,vertices,slot,format,source_format;
    uint64_t vs,ps;
    bool sceneAuthorized;
} G3AirVertPlusComposite;

static inline bool g3AirVertPlusExpandComposite(G3AirVertPlusComposite a,float vertices[20]) {
    if (!a.sceneAuthorized || !vertices || a.width!=1280 || a.height!=960 ||
        a.source_width!=1280 || a.source_height!=960 || a.vertices!=4 || a.slot>=3 ||
        a.format!=0x28e28 || a.source_format!=10 ||
        a.vs!=UINT64_C(0x6d2dc8a4d84593a1) || a.ps!=UINT64_C(0x6d2dc8a47f6d9c23)) return false;
    const float z=vertices[2];
    if (!isfinite(z) || z<0.98f || z>1.0f) return false;
    for (unsigned k=0;k<4;++k) {
        const float *p=vertices+5*k;
        const bool right=k>=2, top=k&1;
        if (p[0]!=(right?1.0f:-1.0f) || p[1]!=(top?0.75f:-0.75f) ||
            p[2]!=z || p[3]!=(right?1280.0f:0.0f) || p[4]!=(top?0.0f:960.0f))
            return false;
    }
    // Guest already rendered the sampled full 4:3 surface. Do not crop,
    // change UV, adjust game camera, scale an old image or touch UI passes.
    for (unsigned k=0;k<4;++k) vertices[5*k+1]=k&1?1.0f:-1.0f;
    return true;
}

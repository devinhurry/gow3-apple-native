// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include "PlayQuality.h"
#include "RenderOptions.h"

static const char *const g3EffectKeys[G3EffectCount]={
    [G3Shadows]="G3_DYNAMIC_SHADOWS", [G3SSAO]="G3_SSAO",
    [G3MotionBlur]="G3_MOTION_BLUR", [G3DepthOfField]="G3_DEPTH_OF_FIELD",
    [G3Bloom]="G3_BLOOM", [G3SoftParticles]="G3_SOFT_PARTICLES"
};

static inline G3PlayQuality g3LaunchQuality(void) {
    G3PlayQuality quality={.singleSample=g3OneSampleRequested(getenv("GOW3_NO_MSAA"),false)};
    for (unsigned i=0;i<G3EffectCount;++i)
        quality.enabled[i]=g3RenderSwitch(g3EffectKeys[i],true);
    return quality;
}

// fxDoF also composites the scene. Keep the draw and its color/depth
// inputs. Only zero the focus terms on a private copy of its constants.
static inline bool g3DisableFocus(void *bytes,size_t size) {
    if (size!=80) return false;
    float f[9];
    memcpy(f,bytes,sizeof(f));
    if (!(f[4]<0 && f[5]<0 && f[6]<0 && f[7]>0 && f[8]>.99f && f[8]<1.01f))
        return false;
    memset(bytes,0,2*sizeof(float));
    memset((unsigned char *)bytes+4*sizeof(float),0,4*sizeof(float));
    return true;
}

static inline unsigned g3PrePlayCap(unsigned value) { return value==30 ? 30 : 0; }
static inline unsigned g3PrePlayOutput(unsigned width) { return width==960 || width==1280 ? width : 0; }
static inline uint64_t g3PrePlayPresentDelay(uint64_t last,uint64_t now,unsigned selected) {
    unsigned cap=g3PrePlayCap(selected);
    if(!cap || !last || now<last) return 0;
    // Round up so the requested maximum cannot be exceeded.
    const uint64_t interval=(1000000000ull+cap-1)/cap;
    return now-last<interval ? interval-(now-last) : 0;
}

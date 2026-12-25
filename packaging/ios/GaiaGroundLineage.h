// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include "EopWriter.h"

typedef enum {
    G3GaiaGroundNoSample, G3GaiaGroundIntermediate, G3GaiaGroundSuperseded,
    G3GaiaGroundNoSnapshot, G3GaiaGroundWrongWriter, G3GaiaGroundDisplayCandidate
} G3GaiaGroundState;
typedef struct {
    unsigned frame,drawOrder,producer,resolve;
    bool directVideo,changedBeforeOutput;
    G3ObservedWriter consumerTarget;
} G3GaiaGroundDraw;
typedef struct {
    bool didRender,actualSnapshot,native720;
    G3ObservedWriter displayed;
} G3GaiaGroundOutput;
static inline G3GaiaGroundState g3_gaia_ground_join(G3GaiaGroundDraw d,G3GaiaGroundOutput v) {
    if(!d.frame || !d.drawOrder || !d.producer || d.resolve<=d.producer) return G3GaiaGroundNoSample;
    if(!d.directVideo) return G3GaiaGroundIntermediate;
    if(d.changedBeforeOutput) return G3GaiaGroundSuperseded;
    if(!v.didRender || !v.actualSnapshot || !v.native720 || !v.displayed.snapshot)
        return G3GaiaGroundNoSnapshot;
    const G3ObservedWriter w=d.consumerTarget,x=v.displayed;
    if(w.slot>=16 || w.snapshot || !w.job || !w.storage || !w.write ||
       w.storage==UINT64_MAX || w.write==UINT64_MAX ||
       w.slot!=x.slot || w.job!=x.job || w.storage!=x.storage || w.write!=x.write)
        return G3GaiaGroundWrongWriter;
    return G3GaiaGroundDisplayCandidate; // Still requires visually verified ground/stencil in THIS output.
}


typedef struct {
    bool enabled;
    unsigned compare,reference,readMask,writeMask;
} G3GaiaStencilFace;
static inline G3GaiaStencilFace g3_gaia_stencil_face(uint32_t control,uint32_t front,uint32_t back,bool backFace) {
    if(!(control&1)) return (G3GaiaStencilFace){0};
    const bool useBack=backFace && (control&128);
    const uint32_t packed=useBack ? back : front;
    return (G3GaiaStencilFace){true,(control>>(useBack ? 20 : 8))&7u,packed&255u,(packed>>8)&255u,(packed>>16)&255u};
}

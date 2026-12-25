// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
typedef struct { bool base, bench; unsigned pass; bool store, owner; } G3ShadowBenchArm;
static inline bool g3_shadow_bench_receiver_arm(G3ShadowBenchArm a) {
    return a.base && (!a.bench || (a.pass!=0 && a.store && a.owner));
}

#include <stdint.h>
#include <math.h>
typedef struct {
    uintptr_t canonicalRoot, registeredRoot, writtenRoot, attachedRoot;
    uint64_t lo, hi, generation, order;
    bool versionless, encoderColorStore, typedAttachment, noAdaptiveToken;
} G3GaiaExactStore;
static inline bool g3_gaia_exact_store(G3GaiaExactStore s) {
    return s.canonicalRoot && s.canonicalRoot==s.registeredRoot && s.canonicalRoot==s.writtenRoot &&
           s.canonicalRoot==s.attachedRoot && s.typedAttachment && s.lo<s.hi && s.generation && !(s.generation&1) && s.order && s.versionless &&
           s.encoderColorStore && s.noAdaptiveToken;
}


typedef struct { unsigned id, frame; } G3GaiaWorldPreview;
static inline bool g3_gaia_world_preview(G3GaiaWorldPreview requested,G3GaiaWorldPreview actual,
                                        unsigned loadedFrame,unsigned now,bool operatorWorld) {
    return operatorWorld && loadedFrame && requested.id && requested.id==actual.id &&
           requested.frame==actual.frame && requested.frame>=loadedFrame &&
           now>=requested.frame && now-requested.frame<=720;
}

typedef enum {
    G3GaiaSampleUnknown, G3GaiaSampleEmptyAtRoot,
    G3GaiaSampleResolveMismatch, G3GaiaSampleMaskSurvives
} G3GaiaSampleState;
typedef struct {
    uint32_t x,y,width,height,frame,observedFrame,slot4Producer,slot3Producer,slot3Resolve;
    uint64_t generation, resolvedGeneration;
    uint8_t sourceSamples,resolveSamples,stencil[2],stencilReference,stencilReadMask;
    bool sameCoordinates, typedSlot4, typedSlot3, stencilKnown, stencilRefKnown,
         qualifiedGround, expectedLinearAverage;
    float sample[2],resolved;
} G3GaiaShadowSample;
static inline G3GaiaSampleState g3_gaia_shadow_sample(G3GaiaShadowSample s) {
    if(!s.qualifiedGround || !s.sameCoordinates || !s.typedSlot4 || !s.typedSlot3 ||
       !s.stencilKnown || !s.stencilRefKnown || s.sourceSamples!=2 || s.resolveSamples!=1 ||
       !s.frame || s.frame!=s.observedFrame || !s.generation || s.generation!=s.resolvedGeneration ||
       !s.slot4Producer || s.slot4Producer!=s.slot3Producer || s.slot3Resolve<=s.slot3Producer ||
       s.x>=s.width || s.y>=s.height || !s.expectedLinearAverage ||
       !isfinite(s.sample[0]) || !isfinite(s.sample[1]) || !isfinite(s.resolved) ||
       s.sample[0]<0 || s.sample[0]>1 || s.sample[1]<0 || s.sample[1]>1 || s.resolved<0 || s.resolved>1)
        return G3GaiaSampleUnknown;
    const float epsilon=2.f/255.f;
    const float average=(s.sample[0]+s.sample[1])*.5f;
    if(fabsf(average-s.resolved)>epsilon) return G3GaiaSampleResolveMismatch;
    if(s.sample[0]<=epsilon && s.sample[1]<=epsilon) return G3GaiaSampleEmptyAtRoot;
    return G3GaiaSampleMaskSurvives;
}

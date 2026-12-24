// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
typedef enum { G3DirtyUnknown, G3DirtyPosted, G3DirtyGlobalPosted, G3DirtyStore,
    G3DirtyCpu, G3DirtyGlobalCpu, G3DirtyRun, G3DirtyMapping, G3DirtyFourBytes } G3DirtyWriter;
typedef struct { uint64_t order, flight, posted; unsigned writer, overlap; } G3DepthOrigin;
static inline void g3_latch_origin(G3DepthOrigin *o,uint64_t prior,G3DepthOrigin next) {
    if(!prior && !o->writer && next.writer) *o=next;
}
static inline unsigned g3_origin_overlap(uint64_t lo,uint64_t hi,uint64_t a,uint64_t b) {
    return lo==a && hi==b ? 1 : lo<b && a<hi ? 2 : 0;
}

// SPDX-License-Identifier: GPL-2.0-or-later
// Adapted from seedds/nxnative 0c679a9, nvn_mtl.m:27392-27424 (ub_snap).
// The exact upstream table size and hash are in the MIT-licensed include.
#pragma once
#import "MetalReplay.h"
#include <string.h>

extern uint64_t runtime_memory_metal_generation(void);
extern int runtime_memory_metal_matches(uintptr_t address,const void *expected,uint64_t size);

typedef struct {
    uint64_t addr,len,copy_len,epoch,generation;
    G3Range copy;
} G3UniformSlot;

// GNM constant/SSBO aliases can describe a full 64 KiB constant window.
// Keep the original slot count and replacement hash. Widen eligibility,
// never the stored size, and still validate every byte before reuse.
enum { G3UniformCount=4096, G3UniformMax=65536 };
static inline unsigned g3UniformIndex(uint64_t addr,uint64_t need) {
    enum { UBQ_MAX = G3UniformMax };
#include "third_party/nxnative/dm/gfx/nvn/ub_slot.inc"
    _Static_assert(UBS_N==G3UniformCount && UBS_MAX==G3UniformMax,"nxnative slot layout");
    return h;
}

typedef struct {
    uint64_t epoch,hits,avoided,misses;
    G3UniformSlot slots[G3UniformCount];
} G3Uniforms;

// The serial replay thread owns this table. Invalidate on every encoder
// change, inside a submission as well as across arena recycling. Never
// dereference the old CPU address unless the epoch still matches.
static inline void g3UniformBegin(G3Uniforms *c) {
    if (!++c->epoch) { memset(c->slots,0,sizeof(c->slots)); ++c->epoch; }
}

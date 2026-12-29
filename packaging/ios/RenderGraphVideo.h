// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "RenderGraphTexture.h"
#import "PresentRing.h"
#include <math.h>

// VideoOut consumes either a live allocation or an EOP snapshot on its own
// serial producer. Its counters and command storage never touch the PM4 graph.
typedef enum { G3VideoBlank, G3VideoBlit, G3VideoGamma } G3VideoOp;
typedef struct {
    G3Picture single;
    uint64_t published, counts[3], native, ring, reusedCommands, reusedSets;
    BOOL pending;
} G3VideoGraph;
typedef struct {
    G3VideoOp op;
    MTLSize size;
    BOOL native, ring, reuseCommands, reuseSet;
} G3VideoPlan;

static inline BOOL g3VideoPlan(G3VideoGraph *graph,G3VideoPlan *plan,G3RGMode mode,
                               id<MTLTexture> target,id<MTLTexture> output,BOOL ring,
                               BOOL pipeline,float gamma) {
    if (!mode || graph->pending || !output || output.textureType!=MTLTextureType2D ||
        output.pixelFormat!=MTLPixelFormatBGRA8Unorm || output.sampleCount!=1) return NO;
    if (target && (target.device!=output.device || target.textureType!=MTLTextureType2D ||
        target.pixelFormat!=MTLPixelFormatBGRA8Unorm_sRGB || target.sampleCount!=1 ||
        target.width!=output.width || target.height!=output.height ||
        g3RGKey(target)==g3RGKey(output) || !isfinite(gamma) || gamma<=0 ||
        (!pipeline && gamma!=1.0f))) return NO;
    *plan=(G3VideoPlan){.op=!target ? G3VideoBlank : pipeline ? G3VideoGamma : G3VideoBlit,
        .size=MTLSizeMake(output.width,output.height,1),.native=g3RGExecuting(mode),.ring=ring};
    graph->pending=YES;
    return YES;
}

// reserveWrite already resets a ring slot and waits for its prior copy by
// producer serialization. The single sink has the same feedback guarantee.
// Any failure leaves pending set, including a timeout with work still live.
static inline G3Picture *g3VideoSlot(G3VideoGraph *graph,G3VideoPlan *plan,
                                      G3Picture *picture,id<MTLTexture> output) {
    if (!graph->pending || !plan->native || plan->ring!=(picture!=NULL)) return NULL;
    if (picture) return picture->tex==output && picture->allocator && picture->cb ? picture : NULL;
    G3Picture *slot=&graph->single;
    if (slot->tex!=output) {
        slot->tex=output;
        slot->view=nil;
        slot->resident=nil;
    }
    if (slot->allocator) {
        [slot->allocator reset];
        plan->reuseCommands=YES;
    } else {
        slot->allocator=[output.device newCommandAllocator];
        slot->cb=[output.device newCommandBuffer];
    }
    return slot->allocator && slot->cb ? slot : NULL;
}

// Called once, only after successful GPU feedback and ring publication.
// A publication can be a repeat flip. It never increments the render count.
static inline void g3VideoPublish(G3VideoGraph *graph,const G3VideoPlan *plan) {
    ++graph->published;
    ++graph->counts[plan->op];
    graph->native+=plan->native;
    graph->ring+=plan->ring;
    graph->reusedCommands+=plan->reuseCommands;
    graph->reusedSets+=plan->reuseSet;
    graph->pending=NO;
}

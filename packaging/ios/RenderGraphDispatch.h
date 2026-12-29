// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Metal/Metal.h>
#include "Bootstrap.h"
#include "RenderGraph.h"

// The PM4 adapter validated the descriptors and workgroup limits. Rebuild
// the grid from the semantic kernel type, including the six cubemap faces.
typedef struct {
    G3RGPlan plan;
    G3RGAccess access;
    MTLSize groups, threads;
} G3RGDispatch;

static inline G3RGKind g3RGGuestKind(const G3Draw *draw) {
    if (draw->depth_sync) return G3RGDepthSync;
    if (draw->depth_samples) return G3RGClear;
    if (!draw->cs) return draw->context ? G3RGGeometry : G3RGPost;
    switch (draw->compute_path) {
        case G3CSCopy: return G3RGCopy;
        case G3CSAmbient: return G3RGAmbient;
        case G3CSVolume: return G3RGVolume;
        case G3CSPrebaked: return G3RGEmbedded;
        default: return G3RGKindCount;
    }
}

static inline bool g3RGPlanDispatch(G3RenderGraph *graph,const G3Draw *draw,G3RGDispatch *work,
                                     const uint32_t threads[3]) {
    G3RGKind kind=g3RGGuestKind(draw);
    work->threads=MTLSizeMake(8,8,1);
    switch (kind) {
        case G3RGCopy: work->groups=MTLSizeMake(draw->flat[32],draw->flat[33],1); break;
        case G3RGAmbient: work->groups=MTLSizeMake(1,1,6); break;
        case G3RGVolume: work->groups=MTLSizeMake(8,4,1); break;
        case G3RGEmbedded:
            if (!threads) return false;
            work->groups=MTLSizeMake(draw->compute_groups[0],draw->compute_groups[1],draw->compute_groups[2]);
            work->threads=MTLSizeMake(threads[0],threads[1],threads[2]);
            break;
        default: return false;
    }
    return work->groups.width && work->groups.height && work->groups.depth &&
        work->threads.width && work->threads.height && work->threads.depth &&
        g3RGPlanOperation(graph,kind,&work->access,&work->plan) && work->plan.reason==G3RGReady;
}

static inline void g3RGEncodeDispatch(id<MTL4ComputeCommandEncoder> encoder,id<MTLComputePipelineState> pipeline,
                                      id<MTL4ArgumentTable> table,const G3RGDispatch *work) {
    [encoder setComputePipelineState:pipeline];
    [encoder setArgumentTable:table];
    [encoder dispatchThreadgroups:work->groups threadsPerThreadgroup:work->threads];
}

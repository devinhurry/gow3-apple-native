// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "PassPlanner.h"
#import "RenderGraphTexture.h"

// The producer owns the pending attachment. Snapshot its physical shape
// and clear values while the guest register file is still current.
typedef struct {
    G3Clear values;
    uint64_t sequence;
    NSUInteger width,height,samples;
} G3RGDepthClear;

static inline bool g3RGDepthTarget(id<MTLTexture> z) {
    return z.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 && !z.parentTexture && !z.buffer &&
           (z.usage&MTLTextureUsageRenderTarget) && z.width && z.height &&
           z.textureType==(z.sampleCount==1 ? MTLTextureType2D : MTLTextureType2DMultisample);
}

static inline bool g3RGStageClear(G3RenderGraph *graph,G3RGDepthClear *state,id<MTLTexture> z,
                                  unsigned width,unsigned height,unsigned samples,float depth,uint32_t stencil) {
    *state=(G3RGDepthClear){.values=g3ClearValues(depth,stencil)};
    if (!graph->mode) return true;
    G3RGPlan plan;
    G3RGAccess access={.writes={g3RGKey(z)},.writeCount=1};
    if (!g3RGPlanOperation(graph,G3RGClear,&access,&plan)) return false;
    if (plan.native) {
        if (!g3RGDepthTarget(z) || !g3Matches(z,width,height) || z.sampleCount!=samples || stencil>255)
            return false;
        state->width=z.width;
        state->height=z.height;
        state->samples=samples;
    }
    state->sequence=plan.sequence;
    return g3RGCommit(graph,&plan,&access);
}

// Validate before opening an encoder. A folded clear uses the geometry
// pass's late store decisions. A standalone clear stores both planes.
static inline bool g3RGAttachClear(G3RenderGraph *graph,const G3RGDepthClear *state,
                                   MTL4RenderPassDescriptor *pass,id<MTLTexture> z,bool folded) {
    if (!z || !pass || graph->failed) return false;
    if (graph->mode && !g3RGBindClear(graph,g3RGKey(z),state->sequence,folded)) return false;
    if (!g3RGExecuting(graph->mode)) {
        g3LoadDepth(pass,z,YES,state->values);
    } else {
        if (!state->values.clear_d || !state->values.clear_s || state->width!=z.width ||
            state->height!=z.height || state->samples!=z.sampleCount) {
            graph->failed=true;
            return false;
        }
        pass.depthAttachment.texture=z;
        pass.stencilAttachment.texture=z;
        pass.depthAttachment.clearDepth=state->values.cd;
        pass.stencilAttachment.clearStencil=state->values.cs;
        pass.depthAttachment.loadAction=pass.stencilAttachment.loadAction=MTLLoadActionClear;
    }
    pass.depthAttachment.storeAction=pass.stencilAttachment.storeAction=
        folded ? MTLStoreActionUnknown : MTLStoreActionStore;
    return true;
}

// GNM decompresses HTILE in place. Native depth has no separate HTILE
// image. The preceding pass must be closed, its current owner valid and
// the requested logical rectangle contained before sealing the read edge.
static inline bool g3RGSyncDepth(G3RenderGraph *graph,id<MTLTexture> z,unsigned width,unsigned height,
                                 bool closed,bool valid) {
    if (!closed || !valid || z.pixelFormat!=MTLPixelFormatDepth32Float_Stencil8 ||
        !g3Contains(z,width,height)) return false;
    if (!graph->mode) return true;
    G3RGPlan plan;
    G3RGAccess access={.reads={g3RGKey(z)},.readCount=1};
    if (!g3RGPlanOperation(graph,G3RGDepthSync,&access,&plan) ||
        (plan.native && !g3RGDepthTarget(z))) return false;
    return g3RGCommit(graph,&plan,&access);
}

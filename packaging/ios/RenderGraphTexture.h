// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "RenderGraph.h"
#import "TextureUpgrade.h"

static inline uint64_t g3RGKey(id<MTLTexture> image) {
    id<MTLTexture> root=g3TextureRoot(image);
    id<MTLBuffer> buffer=root.buffer;
    // Views share the allocation identity. An address recycled within a
    // window can add a false dependency. Never dereference a stored key.
    return (uintptr_t)(__bridge void *)(buffer ? (id)buffer : root);
}

// A single guest draw can require a copy or resolve before its bindings
// are usable. Keep these operations separate from guest ownership counts.
typedef struct {
    G3RGAccess access;
    G3RGPlan plan;
    MTLSize size;
} G3RGTextureWork;

static inline bool g3RGPlanTexture(G3RenderGraph *graph,G3RGKind kind,G3RGTextureWork *work,
                                  id<MTLTexture> source,id<MTLTexture> target,id<MTLTexture> mask) {
    if (!graph->mode) return true;
    if (!g3RGInternal(kind) || !source || !target) return false;
    if (kind==G3RGScanout || kind==G3RGMigrate) {
        // Resize changes dimensions only. Depth and stencil are two views
        // of one allocation and travel together, including every MSAA sample.
        if (mask || source.pixelFormat!=target.pixelFormat || source.sampleCount!=target.sampleCount ||
            source.textureType!=target.textureType ||
            (source.textureType!=MTLTextureType2D && source.textureType!=MTLTextureType2DMultisample) ||
            (source.width==target.width && source.height==target.height) ||
            (kind==G3RGScanout && (source.sampleCount!=1 || source.pixelFormat==MTLPixelFormatDepth32Float_Stencil8)))
            return false;
    } else if (target.sampleCount!=1 || source.width!=target.width || source.height!=target.height ||
               (mask && (mask.width!=target.width || mask.height!=target.height || mask.sampleCount!=1))) return false;
    if (kind==G3RGTemporalDepth && (mask || source.pixelFormat!=MTLPixelFormatDepth32Float_Stencil8 ||
        target.pixelFormat!=MTLPixelFormatR32Float || target.textureType!=MTLTextureType2D ||
        (source.sampleCount!=1 && source.sampleCount!=2) ||
        source.textureType!=(source.sampleCount==1 ? MTLTextureType2D : MTLTextureType2DMultisample))) return false;
    if (kind==G3RGSnapshot && (source.sampleCount!=1 || source.pixelFormat!=target.pixelFormat)) return false;
    if (kind==G3RGColorResolve && (source.sampleCount<=1 || source.pixelFormat!=target.pixelFormat)) return false;
    work->size=MTLSizeMake(target.width,target.height,1);
    work->access=(G3RGAccess){.reads={g3RGKey(source)},.readCount=1,.writes={g3RGKey(target)},.writeCount=1};
    if (mask) work->access.writes[work->access.writeCount++]=g3RGKey(mask);
    return g3RGPlanOperation(graph,kind,&work->access,&work->plan) && work->plan.reason==G3RGReady;
}

static inline bool g3RGFinishTexture(G3RenderGraph *graph,const G3RGTextureWork *work) {
    return !graph->mode || g3RGCommit(graph,&work->plan,&work->access);
}

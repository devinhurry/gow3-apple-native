// SPDX-License-Identifier: GPL-2.0-or-later
// Called after validated live bindings and before issuing the draw. The live
// batch retains all objects. The graph stores only numeric dependency keys.
#pragma once
#import "RenderGraph.h"
#import "VertexInput.h"
#import "DrawState.h"
#import "TextureUpgrade.h"

_Static_assert(2*G3StageTextureLimit<=G3RGInputs,"stage image capacity");
static inline uint64_t g3RGKey(id<MTLTexture> image) {
    id<MTLTexture> root=g3TextureRoot(image);
    id<MTLBuffer> buffer=root.buffer;
    // Views share the allocation identity. An address recycled within a
    // window can add a false dependency. Never dereference a stored key.
    return (uintptr_t)(__bridge void *)(buffer ? (id)buffer : root);
}

static inline G3RGAccess g3RGGeometryAccess(const G3Draw *draw,id<MTLTexture> color,
                                            id<MTLTexture> second,id<MTLTexture> depth,
                                            bool feedback) {
    const uint32_t *c=draw->context;
    G3RGAccess access={
        .feedback=feedback,.predicate=draw->gpu_predicate,.visibility=draw->samples_passed,
        .stencil=(c[0x200]&1)!=0,
        .blend=(color && (c[0x1e0]&(1u<<30))) || (second && (c[0x1e1]&(1u<<30)))
    };
    if (color) access.writes[access.writeCount++]=g3RGKey(color);
    if (second) access.writes[access.writeCount++]=g3RGKey(second);
    if (depth) access.writes[access.writeCount++]=g3RGKey(depth);
    for (unsigned stage=0;stage<2;stage++) {
        const G3TableShadow *table=&g3Tables[stage];
        for (uint32_t bits=table->drawImages;bits;bits&=bits-1)
            access.reads[access.readCount++]=g3RGKey(table->textureOwners[__builtin_ctz(bits)]);
    }
    return access;
}

// Predicated draws use the original indirect argument producer. This direct
// path preserves strips, instance start, signed indexed offsets and byte bounds.
static inline void g3RGEncodeGeometry(id<MTL4RenderCommandEncoder> encoder,const G3Draw *draw,
                                       G3DrawOffsets offsets,MTLGPUAddress indices,NSUInteger bytes) {
    MTLPrimitiveType primitive=draw->strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
    if (indices) {
        [encoder drawIndexedPrimitives:primitive indexCount:draw->index_count
            indexType:draw->index_size==2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
            indexBuffer:indices indexBufferLength:bytes instanceCount:draw->instances
            baseVertex:(int32_t)offsets.vertex baseInstance:offsets.instance];
    } else {
        [encoder drawPrimitives:primitive vertexStart:offsets.vertex vertexCount:draw->index_count
                  instanceCount:draw->instances baseInstance:offsets.instance];
    }
}

static inline G3RGAccess g3RGPostAccess(id<MTLTexture> target,id<MTLTexture> second,
                                        id<MTLTexture> depth,id<MTLTexture> image,
                                        id<MTLTexture> mask,id<MTLTexture> stencil,bool shared) {
    G3RGAccess access={.writes={g3RGKey(target)},.writeCount=1,.sharedTable=shared};
    if (second) access.writes[access.writeCount++]=g3RGKey(second);
    if (depth) access.writes[access.writeCount++]=g3RGKey(depth);
    if (image) access.reads[access.readCount++]=g3RGKey(image);
    if (mask) access.reads[access.readCount++]=g3RGKey(mask);
    if (stencil) access.reads[access.readCount++]=g3RGKey(stencil);
    return access;
}

// Only the single-table fullscreen programs share all vertex/fragment
// resource slots. Separate vertex payloads keep both original tables.
static inline void g3RGPostTables(id<MTL4RenderCommandEncoder> encoder,id<MTL4ArgumentTable> vertex,
                                  id<MTL4ArgumentTable> fragment,const G3RGPlan *plan) {
    if (plan->joinTables) {
        [encoder setArgumentTable:fragment atStages:MTLRenderStageVertex|MTLRenderStageFragment];
    } else {
        [encoder setArgumentTable:vertex ?: fragment atStages:MTLRenderStageVertex];
        [encoder setArgumentTable:fragment atStages:MTLRenderStageFragment];
    }
}

static inline bool g3RGEvent(G3RenderGraph *graph,G3RGKind kind) {
    if (!graph->mode) return true;
    G3RGPlan plan;
    return g3RGPlanDraw(graph,kind,NULL,&plan) && g3RGCommit(graph,&plan,NULL);
}

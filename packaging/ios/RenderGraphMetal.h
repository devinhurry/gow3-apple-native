// SPDX-License-Identifier: GPL-2.0-or-later
// Called after validated live bindings and before issuing the draw. The live
// batch retains all objects. The graph stores only numeric dependency keys.
#pragma once
#import "RenderGraphDispatch.h"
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
                                            bool feedback,uint64_t attachments[3]) {
    const uint32_t *c=draw->context;
    G3RGAccess access={
        .feedback=feedback,.predicate=draw->gpu_predicate,.visibility=draw->samples_passed,
        .stencil=(c[0x200]&1)!=0,
        .blend=(color && (c[0x1e0]&(1u<<30))) || (second && (c[0x1e1]&(1u<<30)))
    };
    __unsafe_unretained id<MTLTexture> outputs[]={color,second,depth};
    for (unsigned i=0;i<3;i++) if (outputs[i]) {
        if (!attachments[i]) attachments[i]=g3RGKey(outputs[i]);
        access.writes[access.writeCount++]=attachments[i];
    }
    for (unsigned stage=0;stage<2;stage++) {
        G3TableShadow *table=&g3Tables[stage];
        for (uint32_t bits=table->drawImages;bits;bits&=bits-1) {
            unsigned slot=__builtin_ctz(bits);
            if (!table->graphKeys[slot]) table->graphKeys[slot]=g3RGKey(table->textureOwners[slot]);
            access.reads[access.readCount++]=table->graphKeys[slot];
        }
    }
    return access;
}

// Predicate arguments are populated by the same ordered GPU producer.
// Never read the predicate back or replace the conditional draw on the CPU.
static inline void g3RGEncodeGeometry(id<MTL4RenderCommandEncoder> encoder,const G3Draw *draw,
                                       G3DrawOffsets offsets,MTLGPUAddress indices,NSUInteger bytes,
                                       MTLGPUAddress indirect) {
    MTLPrimitiveType primitive=draw->strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
    if (indirect) {
        [encoder drawIndexedPrimitives:primitive indexType:draw->index_size==2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
            indexBuffer:indices indexBufferLength:bytes indirectBuffer:indirect];
    } else if (draw->index_address) {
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

static inline void g3RGEncodePost(id<MTL4RenderCommandEncoder> encoder,BOOL explicitVertices,unsigned count) {
    BOOL strip=!explicitVertices || count==4;
    [encoder drawPrimitives:strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle
                vertexStart:0 vertexCount:strip ? 4 : (count ?: 3)];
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
    if (!g3RGInternal(kind) || !source || !target || target.sampleCount!=1 ||
        source.width!=target.width || source.height!=target.height ||
        (mask && (mask.width!=target.width || mask.height!=target.height || mask.sampleCount!=1))) return false;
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

static inline void g3RGResolveAttachment(MTL4RenderPassDescriptor *pass,id<MTLTexture> source,
                                         id<MTLTexture> target) {
    // Later guest views may still sample individual MSAA samples.
    MTLRenderPassColorAttachmentDescriptor *color=pass.colorAttachments[0];
    color.texture=source;
    color.resolveTexture=target;
    color.loadAction=MTLLoadActionLoad;
    color.storeAction=MTLStoreActionStoreAndMultisampleResolve;
}

static inline bool g3RGDepthOperation(G3RenderGraph *graph,G3RGKind kind,id<MTLTexture> depth) {
    if (!graph->mode) return true;
    G3RGAccess access={0};
    G3RGPlan plan;
    if (kind==G3RGClear) access.writes[access.writeCount++]=g3RGKey(depth);
    else if (kind==G3RGDepthSync) access.reads[access.readCount++]=g3RGKey(depth);
    else return false;
    return g3RGPlanOperation(graph,kind,&access,&plan) && g3RGCommit(graph,&plan,&access);
}

static inline bool g3RGEvent(G3RenderGraph *graph,G3RGKind kind) {
    if (!graph->mode) return true;
    G3RGPlan plan;
    return g3RGPlanOperation(graph,kind,NULL,&plan) && g3RGCommit(graph,&plan,NULL);
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "ComputeBinding.h"
#import "ComputeShader.h"
#import "GuestAux.h"
#import "MetalStageReads.h"
#import "RenderGraphDispatch.h"

extern int runtime_memory_metal_snapshot(uintptr_t,void *,uint64_t);
extern uint64_t runtime_memory_metal_generation(void);
extern int runtime_memory_write_backing_if_generation(uintptr_t,const void *,uint64_t,uint64_t,uint64_t *);

typedef struct {
    __strong id<MTLBuffer> buffers[12];
    __strong id<MTL4ArgumentTable> table;
} G3EmbeddedBindings;

// The caller checks backing ownership and contiguous physical mappings
// for every descriptor, including aliases skipped by the upload plan.
static inline BOOL g3StageEmbedded(id<MTLDevice> device,id<MTLResidencySet> residency,NSMutableArray *objects,
                                   G3RGMode mode,uint64_t generation,const G3ComputeStage *stage,BOOL pushSizes,
                                   G3ComputeView *view,G3ComputeSpan *spans,G3EmbeddedBindings *bindings,
                                   NSError **error) {
    BOOL native=g3RGExecuting(mode);
    unsigned count=stage->buffers,used=0;
    G3ComputeSlice slices[12];
    if (!g3ComputePlan(view,count,spans) || (stage->writtenBuffers>>count) ||
        (stage->writtenBuffers&stage->flatSlots) || (stage->flatSlots>>count) ||
        __builtin_popcount(stage->writtenBuffers)>1) return NO;
    if (native && !g3ComputeSlices(view,count,spans,slices,&used)) return NO;
    BOOL needsDummy=!native;
    for (unsigned i=0;i<count;i++) {
        if (!view[i].bytes && !(stage->flatSlots&(1u<<i))) needsDummy=YES;
        if (!spans[i].hi) continue;
        NSUInteger size=(NSUInteger)(spans[i].hi-spans[i].lo);
        id<MTLBuffer> data=[device newBufferWithLength:size options:MTLResourceStorageModeShared];
        if (!data.contents) return NO;
        if (!native) memset(data.contents,0,size);
        bindings->buffers[i]=data;
        [residency addAllocation:data];
        [objects addObject:data];
    }
    if (native) {
        // The slices cover every byte, including unwritten output tails.
        G3StageRead reads[G3ComputeReadLimit];
        for (unsigned i=0;i<used;i++) {
            G3ComputeSlice r=slices[i];
            uint8_t *dst=bindings->buffers[r.root].contents;
            reads[i]=(G3StageRead){r.address,dst+r.offset,r.bytes};
        }
        if (used && !runtime_memory_metal_compute_stage(reads,used,generation)) return NO;
    } else {
        for (unsigned i=0;i<count;i++) if (view[i].bytes) {
            unsigned root=g3ComputeRoot(view,i);
            uint8_t *dst=bindings->buffers[root].contents;
            if (!runtime_memory_metal_snapshot(view[i].address,dst+(view[i].physical-spans[root].lo),view[i].bytes)) return NO;
        }
    }
    enum { FlatStart=512, FlatCapacity=4096 };
    _Static_assert(G3_AUX_GCN_SIZE<=FlatStart,"compute AUX overlaps flat buffer");
    if (stage->flatWords>FlatCapacity/sizeof(uint32_t)) return NO;
    id<MTLBuffer> aux=[device newBufferWithLength:FlatStart+FlatCapacity options:MTLResourceStorageModeShared];
    id<MTLBuffer> dummy=needsDummy ? [device newBufferWithLength:256 options:MTLResourceStorageModeShared] : nil;
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=stage->buffers+1;
    layout.maxTextureBindCount=stage->images;
    id<MTL4ArgumentTable> table=[device newArgumentTableWithDescriptor:layout error:error];
    if (!aux.contents || aux.gpuAddress%G3_AUX_ALIGNMENT || (needsDummy && !dummy.contents) || !table) return NO;
    memset(aux.contents,0,aux.length);
    if (dummy) memset(dummy.contents,0,dummy.length);
    memcpy((uint8_t *)aux.contents+FlatStart,stage->flat,stage->flatWords*4);
    [table setAddress:aux.gpuAddress atIndex:0];
    G3GcnAux *push=aux.contents;
    for (unsigned i=0;i<stage->buffers;i++) {
        MTLGPUAddress address=dummy.gpuAddress;
        if (stage->flatSlots&(1u<<i)) {
            address=aux.gpuAddress+FlatStart;
            if (pushSizes && !g3GcnBufferSize(push,i,stage->flatWords*4)) return NO;
        } else if (view[i].bytes) {
            unsigned root=g3ComputeRoot(view,i);
            address=bindings->buffers[root].gpuAddress+(view[i].physical-spans[root].lo);
            if (pushSizes && !g3GcnBufferSize(push,i,view[i].bytes)) return NO;
        }
        if (!address) return NO;
        [table setAddress:address atIndex:i+1];
    }
    [residency addAllocation:aux];
    [objects addObjectsFromArray:@[aux,table]];
    if (dummy) { [residency addAllocation:dummy]; [objects addObject:dummy]; }
    bindings->table=table;
    return YES;
}

// Overlapping views have a single graph read. A partial write keeps the
// prior bytes of the same allocation as an input, even for a 3D output.
static inline BOOL g3RGPlanEmbedded(G3RenderGraph *graph,const G3Draw *draw,const G3ComputeStage *stage,
                                   const G3ComputeView *view,const G3EmbeddedBindings *bindings,
                                   uint64_t volumeKey,G3RGDispatch *work) {
    if (draw->compute_path!=G3CSPrebaked || !draw->cs || stage->buffers>12 ||
        stage->writtenImages!=!!volumeKey || stage->images!=!!volumeKey ||
        (volumeKey && stage->writtenBuffers) || __builtin_popcount(stage->writtenBuffers)>1 ||
        (stage->writtenBuffers>>stage->buffers)) return NO;
    G3RGAccess access={0};
    for (unsigned i=0;i<stage->buffers;i++) {
        if (bindings->buffers[i])
            access.reads[access.readCount++]=(uintptr_t)(__bridge void *)bindings->buffers[i];
        if (stage->writtenBuffers&(1u<<i)) {
            if (!view[i].bytes) return NO;
            id<MTLBuffer> resource=bindings->buffers[g3ComputeRoot(view,i)];
            access.writes[access.writeCount++]=(uintptr_t)(__bridge void *)resource;
        }
    }
    if (volumeKey) {
        access.reads[access.readCount++]=volumeKey;
        access.writes[access.writeCount++]=volumeKey;
    }
    work->access=access;
    return g3RGPlanDispatch(graph,draw,work,stage->threads);
}

static inline BOOL g3EmbeddedWriteBuffer(const G3EmbeddedBindings *bindings,const G3ComputeView *view,
                                         const G3ComputeSpan *spans,unsigned i,uint64_t generation,
                                         uint64_t *physical) {
    unsigned root=g3ComputeRoot(view,i);
    id<MTLBuffer> data=bindings->buffers[root];
    uint64_t offset=view[i].physical-spans[root].lo;
    if (!data.contents || offset>data.length || !view[i].bytes || view[i].bytes>data.length-offset) return NO;
    return runtime_memory_write_backing_if_generation(view[i].address,(const uint8_t *)data.contents+offset,
                view[i].bytes,generation,physical) && *physical==view[i].physical;
}

// The partial grid leaves part of the volume untouched. Reuse the upload
// scratch for readback only after the Metal 4 queue has completed.
enum { G3EmbeddedRow=64*8,G3EmbeddedPlane=32*G3EmbeddedRow,G3EmbeddedBytes=16*G3EmbeddedPlane };

static inline id<MTLTexture> g3EmbeddedVolume(id<MTLDevice> device,uintptr_t address,NSMutableData *pixels,uint64_t generation) {
    if (pixels.length!=G3EmbeddedBytes) return nil;
    G3StageRead read={address,pixels.mutableBytes,G3EmbeddedBytes};
    if (!runtime_memory_metal_compute_stage(&read,1,generation)) return nil;
    MTLTextureDescriptor *texture=[MTLTextureDescriptor new];
    texture.textureType=MTLTextureType3D;
    texture.pixelFormat=MTLPixelFormatRGBA16Float;
    texture.width=64;texture.height=32;texture.depth=16;
    texture.storageMode=MTLStorageModeShared;
    texture.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite|MTLTextureUsagePixelFormatView;
    id<MTLTexture> output=[device newTextureWithDescriptor:texture];
    if (!output) return nil;
    [output replaceRegion:MTLRegionMake3D(0,0,0,64,32,16) mipmapLevel:0 slice:0
                withBytes:pixels.bytes bytesPerRow:G3EmbeddedRow bytesPerImage:G3EmbeddedPlane];
    return output;
}

static inline BOOL g3EmbeddedWriteVolume(id<MTLTexture> output,NSMutableData *pixels,uintptr_t address,
                                         uint64_t expected,uint64_t generation,uint64_t *physical) {
    if (!output || pixels.length!=G3EmbeddedBytes) return NO;
    [output getBytes:pixels.mutableBytes bytesPerRow:G3EmbeddedRow bytesPerImage:G3EmbeddedPlane
          fromRegion:MTLRegionMake3D(0,0,0,64,32,16) mipmapLevel:0 slice:0];
    return runtime_memory_write_backing_if_generation(address,pixels.bytes,G3EmbeddedBytes,generation,physical) &&
           *physical==expected;
}

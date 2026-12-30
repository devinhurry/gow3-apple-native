// SPDX-License-Identifier: GPL-2.0-or-later
// Embedded compute dispatches. Each connected set of overlapping guest
// buffer ranges gets one Metal allocation so the kernel sees real aliases.
// A dispatch is made synchronous before its writes are copied to guest memory.
#include "RenderGraphCompute.h"

- (BOOL)embeddedCompute:(const G3Draw *)draw error:(NSError **)error {
    if (!draw->shader || !_computeShaders) return NO;
    // CPU-side resource tables must observe all preceding GPU writes.
    if (![self drainFor:G3DispatchInputs error:error] || ![_replay begin:error]) return NO;
    G3ComputeStage stage={0};G3LiveResult live={0};char why[512]={0};
    if (!g3ComputeResolve(_computeShaders,draw->cs,draw->shader,g3LiveRead,NULL,&stage,&live,why,sizeof why)) {
        g3_render_compute_rejection(draw->cs,!strcmp(why,"no compatible offline compute specialization")
                                    ? G3ComputeIncompatible : G3ComputeDescriptor);
        g3RenderLog("gnm-compute-rejected cs=%016llx reason=%s",draw->cs,why);
        return NO;
    }
    id<MTLLibrary> library=g3LiveLibrary(_compiler,_computeLibraries,live,error);
    if (!library) {
        g3_render_compute_rejection(draw->cs,G3ComputeLibrary);
        return NO;
    }
    G3LiveLibrarySlot *slot=&_computeLibraries[live.slot];
    id<MTLComputePipelineState> pipeline=slot->computePipeline;
    if (!pipeline) {
        if (slot->prebaked)
            [_pipelineCache registerPrebakedLibrary:library bytes:live.library length:live.librarySize];
        NSString *key=[NSString stringWithFormat:@"g3_compute_%016llx",draw->cs];
        MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];
        desc.computeFunctionDescriptor=function(library,@"g3_live");
        MTL4PipelineOptions *options=[MTL4PipelineOptions new];
        options.shaderReflection=MTL4ShaderReflectionBindingInfo | MTL4ShaderReflectionBufferTypeInfo;
        desc.options=options;
        pipeline=[_pipelineCache computeForKey:key descriptor:desc error:error];
        int auxLayout=g3LiveAuxLayout(pipeline.reflection.bindings,@"compute",key);
        if (!pipeline || auxLayout==G3AuxInvalid) {
            g3_render_compute_rejection(draw->cs,G3ComputePipeline);
            return NO;
        }
        slot->computeHasPush=auxLayout==G3_AUX_GCN;
        slot->computePipeline=pipeline;
    }
    MTLSize deviceLimit=_device.maxThreadsPerThreadgroup;
    if (!stage.threads[0] || stage.threads[0]>deviceLimit.width ||
        !stage.threads[1] || stage.threads[1]>deviceLimit.height ||
        !stage.threads[2] || stage.threads[2]>deviceLimit.depth) return NO;
    uint64_t threads=(uint64_t)stage.threads[0]*stage.threads[1]*stage.threads[2];
    if (threads>pipeline.maxTotalThreadsPerThreadgroup ||
        __builtin_popcount(stage.writtenBuffers)>1 || __builtin_popcount(stage.writtenImages)>1 ||
        (stage.writtenBuffers && stage.writtenImages)) return NO;

    uint64_t generation=runtime_memory_metal_generation();
    if ((generation&1) || stage.buffers>12) return NO;
    G3ComputeView view[12]={0};G3ComputeSpan spans[12]={0};G3EmbeddedBindings bindings={0};
    for (unsigned i=0;i<stage.buffers;i++) {
        if (stage.flatSlots&(1u<<i)) continue;
        view[i].address=(uintptr_t)stage.bufferAddress[i];
        view[i].bytes=stage.bufferBytes[i];
        if ((stage.writtenBuffers&(1u<<i)) && !view[i].bytes) return NO;
        if (!view[i].bytes) continue;
        uint64_t capacity=0;
        if (!view[i].address || (view[i].address&3) || view[i].bytes>32u*1024*1024 ||
            ![_replay backingCurrent:view[i].address bytes:view[i].bytes]) return NO;
        view[i].fd=runtime_memory_metal_window(view[i].address,view[i].bytes,&view[i].physical,&capacity);
        if (view[i].fd<0 || view[i].physical>capacity || view[i].bytes>capacity-view[i].physical) return NO;
    }
    id<MTLResidencySet> residency=_replay.residency;
    id<MTL4CommandBuffer> commands=_replay.commands;
    if (!residency || !commands) return NO;
    NSMutableArray *objects=[NSMutableArray arrayWithObjects:commands,residency,pipeline,library,nil];
    if (!g3StageEmbedded(_device,residency,objects,_graph.mode,generation,&stage,slot->computeHasPush,
                         view,spans,&bindings,error)) return NO;
    id<MTL4ArgumentTable> table=bindings.table;

    id<MTLTexture> output=nil;
    uintptr_t outputAddress=0;
    uint64_t outputPhysical=0,outputCapacity=0;
    NSMutableData *pixels=nil;
    if (stage.images) {
        if (draw->cs!=0x40e31a6e952b7ec1ULL || stage.images!=1 || stage.writtenImages!=1 ||
            stage.threads[0]!=8 || stage.threads[1]!=8 || stage.threads[2]!=1 ||
            draw->compute_groups[0]>2 || draw->compute_groups[1]>4 || draw->compute_groups[2]!=1) return NO;
        const uint32_t *t=stage.descriptors+stage.imageAt[0];
        if (((t[1]>>20)&1023)!=0x1cc || t[2]!=0x7c03f || t[3]!=0xa0800977 || t[4]!=0x7e00f) return NO;
        outputAddress=((uintptr_t)t[0] | ((uintptr_t)(t[1]&63)<<32))<<8;
        int fd=runtime_memory_metal_window(outputAddress,G3EmbeddedBytes,&outputPhysical,&outputCapacity);
        if (fd<0 || outputPhysical>outputCapacity || G3EmbeddedBytes>outputCapacity-outputPhysical ||
            ![_replay backingCurrent:outputAddress bytes:G3EmbeddedBytes]) return NO;
        for (unsigned i=0;i<stage.buffers;i++)
            if (view[i].bytes && fd==view[i].fd &&
                g3ComputeOverlap(outputPhysical,G3EmbeddedBytes,view[i].physical,view[i].bytes)) return NO;
        // Earlier compute programs may own an unsynchronized GPU-only volume.
        // Do not guess its contents. Our own volumes were copied back after
        // their last dispatch, so the current guest bytes are authoritative.
        id<MTLTexture> old=G3_SURFACE_GET(outputAddress);
        if (old && old!=_computeSyncedVolumes[@(outputAddress)]) return NO;
        pixels=[NSMutableData dataWithLength:G3EmbeddedBytes];
        output=g3EmbeddedVolume(_device,outputAddress,pixels,generation);
        if (!output) return NO;
        [residency addAllocation:output];[table setTexture:output.gpuResourceID atIndex:0];
        [objects addObject:output];
    } else if (stage.writtenImages) return NO;
    if (runtime_memory_metal_generation()!=generation) return NO;
    G3RGDispatch work={0};
    if (_graph.mode && !g3RGPlanEmbedded(&_graph,draw,&stage,view,&bindings,output ? g3RGKey(output) : 0,&work))
        return NO;
    id<MTL4ComputeCommandEncoder> encoder=[commands computeCommandEncoder];
    if (!encoder) return NO;
    orderedCompute(encoder);g3ProfileStart(encoder,'C',nil);
    G3_GRAPH(g3GraphImage("write",0,output));
    g3ProfileProgram(encoder,"embedded-compute",draw->cs,draw->compute_groups[0],draw->compute_groups[1],draw->compute_groups[2]);
#if defined(G3_HOST_EOP_PROBE)
    if (g3FixedActive()) {
        NSMutableArray *writes=[NSMutableArray array];
        if (output) [writes addObject:output];
        for (unsigned i=0;i<stage.buffers;i++) if ((stage.writtenBuffers&(1u<<i)) && view[i].bytes)
            [writes addObject:bindings.buffers[g3ComputeRoot(view,i)]];
        g3FixedCompute(commands,writes,NULL,0);
    }
#endif
    if (work.plan.native) g3RGEncodeDispatch(encoder,pipeline,table,&work);
    else {
        [encoder setComputePipelineState:pipeline];
        [encoder setArgumentTable:table];
        [encoder dispatchThreadgroups:MTLSizeMake(draw->compute_groups[0],draw->compute_groups[1],draw->compute_groups[2])
           threadsPerThreadgroup:MTLSizeMake(stage.threads[0],stage.threads[1],stage.threads[2])];
    }
    g3ProfileEnd(encoder,0,'C');[encoder endEncoding];[_replay encoded:objects];
    if (_graph.mode && !g3RGCommit(&_graph,&work.plan,&work.access)) return NO;
    if (![self drainFor:G3DispatchOutputs error:error] || runtime_memory_metal_generation()!=generation) return NO;
    for (unsigned i=0;i<stage.buffers;i++) {
        if (!(stage.writtenBuffers&(1u<<i)) || !view[i].bytes) continue;
        uint64_t physical=UINT64_MAX;
        if (!g3EmbeddedWriteBuffer(&bindings,view,spans,i,generation,&physical)) {
            g3_render_compute_rejection(draw->cs,G3ComputeWriteback);
            return NO;
        }
        uint32_t runs[]={0,(uint32_t)view[i].bytes};
        [_replay wroteRuns:runs count:1 physical:&physical];
    }
    if (output) {
        uint64_t physical=UINT64_MAX;
        if (!g3EmbeddedWriteVolume(output,pixels,outputAddress,outputPhysical,generation,&physical)) {
            g3_render_compute_rejection(draw->cs,G3ComputeWriteback);
            return NO;
        }
        uint32_t runs[]={0,(uint32_t)G3EmbeddedBytes};
        [_replay wroteRuns:runs count:1 physical:&physical];
        [self invalidateColorResolveAt:outputAddress];
        G3_SURFACE_PUT(outputAddress,output);
        if (!_computeSyncedVolumes) _computeSyncedVolumes=[NSMutableDictionary dictionary];
        _computeSyncedVolumes[@(outputAddress)]=output;
    }
    return runtime_memory_metal_generation()==generation;
}

// SPDX-License-Identifier: GPL-2.0-or-later
// Local Metal 4 execution fixture. Shader libraries are supplied externally.
#import <Metal/Metal.h>
#include <stdint.h>
#include <string.h>
#include "QueueOrder.h"

#define REQUIRE(x) do { if (!(x)) {fprintf(stderr,"compute check %d: %s\n",__LINE__,#x);return NO;} } while (0)
#include "RenderGraphCompute.h"
#include "RenderGraphEvents.h"

extern void computeMemory(uint8_t **primary,uint8_t **alias);
extern void computeInvalidate(void);
extern unsigned computeBytes,computeCalls;
static unsigned totalBytes[2],totalCalls[2];
extern int runtime_memory_metal_window(uintptr_t,uint64_t,uint64_t *,uint64_t *);

enum { MappingBytes=512*1024, VolumeOffset=64*1024 };
static uint8_t *primary,*second;

static BOOL exercise(id<MTLDevice> device,id<MTLComputePipelineState> pipeline,uint64_t kernel,
                     BOOL volume,unsigned alias,BOOL enabled,G3RGMode mode,BOOL invalidate,
                     NSMutableData *reference) {
    const BOOL native=mode==G3RGStrict;
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTL4CommandBuffer> commands=[device newCommandBuffer];
    id<MTLResidencySet> residency=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    REQUIRE(allocator && queue && commands && residency);
    const unsigned from=1024,to=alias==0 ? 2048 : alias==1 ? from : alias==2 ? from+64 : from-64;
    memset(primary,0x73,MappingBytes);
    memset(primary+from,0,volume ? 16384 : 128);
    G3ComputeStage stage={.buffers=volume?2:4,.images=volume,.writtenImages=volume,
                          .writtenBuffers=volume?0:4,.flatSlots=volume?2:8,.flatWords=volume?1024:16,
                          .threads={volume?8:64,volume?8:1,1}};
    stage.flat[10]=32;
    G3ComputeView view[12]={0};
    G3ComputeSpan spans[12]={0};
    if (volume) {
        view[0]=(G3ComputeView){.address=(uintptr_t)primary+from,.bytes=16384};
        uint16_t *q=(uint16_t *)(primary+VolumeOffset);
        for (unsigned j=0;j<G3EmbeddedBytes/2;j++) q[j]=0x3c00;
    } else {
        uint32_t params[8]={enabled,1};
        memcpy(primary+256,params,sizeof params);
        memset(second+to,0x5a,128);
        view[0]=(G3ComputeView){.address=(uintptr_t)primary+256,.bytes=32};
        view[1]=(G3ComputeView){.address=(uintptr_t)primary+from,.bytes=128};
        view[2]=(G3ComputeView){.address=(uintptr_t)second+to,.bytes=128};
    }
    float value=0.625f;
    memcpy(primary+from,&value,sizeof value);
    NSData *original=[NSData dataWithBytes:primary length:MappingBytes];
    uint64_t generation=runtime_memory_metal_generation();
    REQUIRE(!(generation&1));
    for (unsigned i=0;i<stage.buffers;i++) if (view[i].bytes) {
        uint64_t capacity=0;
        view[i].fd=runtime_memory_metal_window(view[i].address,view[i].bytes,&view[i].physical,&capacity);
        REQUIRE(view[i].fd>=0 && view[i].physical+view[i].bytes<=capacity);
    }
    NSMutableArray *objects=[NSMutableArray array];
    G3EmbeddedBindings bindings={0};
    computeBytes=computeCalls=0;
    REQUIRE(g3StageEmbedded(device,residency,objects,mode,generation,&stage,YES,view,spans,&bindings,NULL));
    unsigned roots=volume ? 1 : alias ? 2 : 3;
    REQUIRE(objects.count==roots+2+!native);
    if (!volume) REQUIRE((g3ComputeRoot(view,1)==g3ComputeRoot(view,2))==(alias!=0));
    id<MTLTexture> texture=nil;
    NSMutableData *pixels=nil;
    uintptr_t address=(uintptr_t)second+VolumeOffset;
    uint64_t physical=UINT64_MAX,capacity=0;
    if (volume) {
        REQUIRE(runtime_memory_metal_window(address,G3EmbeddedBytes,&physical,&capacity)>=0 && physical==VolumeOffset);
        pixels=[NSMutableData dataWithLength:G3EmbeddedBytes];
        texture=g3EmbeddedVolume(device,address,pixels,generation);
        REQUIRE(texture);
        [residency addAllocation:texture];
        [bindings.table setTexture:texture.gpuResourceID atIndex:0];
    }
    unsigned overlap=alias==0 ? 0 : alias==1 ? 128 : 64;
    unsigned expectedBytes=volume ? 16384+G3EmbeddedBytes : 288-(native ? overlap : 0);
    REQUIRE(computeBytes==expectedBytes && computeCalls==(volume ? 2 : native ? 1 : 3));
    if (!invalidate) {
        totalCalls[native]+=computeCalls;
        totalBytes[native]+=computeBytes;
    }
    REQUIRE(runtime_memory_metal_generation()==generation);
    G3RenderGraph graph={.mode=mode};
    G3Draw draw={.cs=kernel,.compute_path=G3CSPrebaked,.compute_groups={1,1,1}};
    G3RGDispatch work={0};
    REQUIRE(g3RGPacketBegin(&graph,1,0,0x15,false,G3RGPredicateOff,0,false));
    uint64_t volumeKey=(uintptr_t)(__bridge void *)texture;
    // A volume must have a texture writer. A buffer must have exactly
    // the original non-flat writable view. Reject before claiming a node.
    G3ComputeStage invalid=stage;
    if (volume) invalid.writtenImages=0;
    else invalid.writtenBuffers|=1;
    REQUIRE(!g3RGPlanEmbedded(&graph,&draw,&invalid,view,&bindings,volumeKey,&work));
    REQUIRE(!graph.sequence && !graph.owners);
    REQUIRE(g3RGPlanEmbedded(&graph,&draw,&stage,view,&bindings,volumeKey,&work));
    REQUIRE(work.plan.kind==G3RGEmbedded && work.plan.native==native);
    REQUIRE(work.access.readCount==roots+volume && work.access.writeCount==1);
    unsigned readers=0;
    for (unsigned j=0;j<work.access.readCount;j++) readers+=work.access.reads[j]==work.access.writes[0];
    REQUIRE(readers==1);
    [commands beginCommandBufferWithAllocator:allocator];[commands useResidencySet:residency];
    id<MTL4ComputeCommandEncoder> encoder=[commands computeCommandEncoder];REQUIRE(encoder);
    orderedCompute(encoder);
    if (native) g3RGEncodeDispatch(encoder,pipeline,bindings.table,&work);
    else {
        [encoder setComputePipelineState:pipeline];
        [encoder setArgumentTable:bindings.table];
        [encoder dispatchThreadgroups:MTLSizeMake(1,1,1)
               threadsPerThreadgroup:volume ? MTLSizeMake(8,8,1) : MTLSizeMake(64,1,1)];
    }
    [encoder endEncoding];
    REQUIRE(g3RGCommit(&graph,&work.plan,&work.access) && g3RGVerifyOwner(&graph,0,G3RGEmbedded));
    REQUIRE(g3RGPacketEnd(&graph) && g3RGPacketsComplete(&graph) && g3RGJobComplete(&graph,0));
    REQUIRE(graph.stats.dispatchNative==native && graph.stats.kinds[G3RGEmbedded]==1);
    [commands endCommandBuffer];[residency commit];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);__block NSError *failure=nil;
    MTL4CommitOptions *options=[MTL4CommitOptions new];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {failure=feedback.error;dispatch_semaphore_signal(done);}];
    const id<MTL4CommandBuffer> batch[]={commands};[queue commit:batch count:1 options:options];
    REQUIRE(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,15*NSEC_PER_SEC)) && !failure);
    REQUIRE(!memcmp(original.bytes,primary,MappingBytes));
    if (invalidate) computeInvalidate();
    uint64_t written=UINT64_MAX;
    BOOL success=volume ? g3EmbeddedWriteVolume(texture,pixels,address,physical,generation,&written)
                        : g3EmbeddedWriteBuffer(&bindings,view,spans,2,generation,&written);
    if (invalidate) {
        REQUIRE(!success && written==UINT64_MAX && runtime_memory_metal_generation()!=generation);
        REQUIRE(!memcmp(original.bytes,primary,MappingBytes));
        G3EmbeddedBindings stale={0};
        REQUIRE(!g3StageEmbedded(device,residency,objects,mode,generation,&stage,YES,view,spans,&stale,NULL));
        if (volume) REQUIRE(!g3EmbeddedVolume(device,address,pixels,generation));
        REQUIRE(!stale.table && computeBytes==expectedBytes);
        return YES;
    }
    REQUIRE(success && written==(volume ? VolumeOffset : to));
    REQUIRE(runtime_memory_metal_generation()==generation);
    NSMutableData *expected=[original mutableCopy];
    if (volume) {
        const uint16_t *q=(const uint16_t *)(primary+VolumeOffset);
        for (unsigned z=0;z<16;z++) for (unsigned y=0;y<32;y++) for (unsigned x=0;x<64;x++) {
            const uint16_t *v=q+((z*32+y)*64+x)*4;
            if (x>=32 || y>=8) for (unsigned c=0;c<4;c++) REQUIRE(v[c]==0x3c00);
            else if (!z) for (unsigned c=0;c<4;c++) REQUIRE(v[c]==0);
        }
        memcpy((uint8_t *)expected.mutableBytes+VolumeOffset,pixels.bytes,G3EmbeddedBytes);
    } else if (enabled) {
        float result[4]={value,0,0,0};
        memcpy((uint8_t *)expected.mutableBytes+to,result,sizeof result);
    }
    REQUIRE(!memcmp(expected.bytes,primary,MappingBytes));
    if (!native) [reference setData:expected];
    else REQUIRE([reference isEqualToData:expected]);
    return YES;
}
int main(int argc,const char **argv) { @autoreleasepool {
    if (argc!=2) return 2;
    BOOL volume=!strcmp(argv[1],"40e31a6e952b7ec1");
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    if (![device supportsFamily:MTLGPUFamilyMetal4]) return 77;
    NSError *error=nil;
    NSData *data=[NSFileHandle.fileHandleWithStandardInput readDataToEndOfFile];
    dispatch_data_t bytes=dispatch_data_create(data.bytes,data.length,nil,^{(void)data;});
    id<MTLLibrary> library=[device newLibraryWithData:bytes error:&error];
    id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
    MTL4LibraryFunctionDescriptor *fn=[MTL4LibraryFunctionDescriptor new];fn.library=library;fn.name=@"g3_live";
    MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];desc.computeFunctionDescriptor=fn;
    id<MTLComputePipelineState> pipeline=[compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:nil error:&error];
    if (!pipeline) {NSLog(@"%@",error);return 1;}
    uint64_t kernel=strtoull(argv[1],NULL,16);
    computeMemory(&primary,&second);
    unsigned comparisons=0;
    for (unsigned alias=0;alias<(volume ? 1 : 4);alias++)
        for (unsigned enabled=volume;enabled<2;enabled++) @autoreleasepool {
            NSMutableData *reference=[NSMutableData data];
            if (!exercise(device,pipeline,kernel,volume,alias,enabled,G3RGObserve,NO,reference) ||
                !exercise(device,pipeline,kernel,volume,alias,enabled,G3RGStrict,NO,reference)) return 1;
            ++comparisons;
        }
    if (!exercise(device,pipeline,kernel,volume,0,YES,G3RGStrict,YES,nil)) return 1;
    printf("Metal 4 comparisons=%u bytes=%u stale=1 upload=%u/%u calls=%u/%u\n",
           comparisons,comparisons*MappingBytes,totalBytes[0],totalBytes[1],totalCalls[0],totalCalls[1]);
    return 0;
} }

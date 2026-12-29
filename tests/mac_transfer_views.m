// SPDX-License-Identifier: GPL-2.0-or-later
// A real Metal 4 dispatch writing all 128 bits of each integer texel.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "TransferView.inc"
#include "../packaging/ios/RenderGraphDispatch.h"
#include "../packaging/ios/QueueOrder.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); return 1; } } while (0)

int main(int argc,const char **argv) { @autoreleasepool {
    CHECK(argc==2);
    id<MTLDevice> d=MTLCreateSystemDefaultDevice();
    if (![d supportsFamily:MTLGPUFamilyMetal4]) return 77;
    id<MTL4Compiler> compiler=[d newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:NULL];
    MTL4LibraryFunctionDescriptor *f=[MTL4LibraryFunctionDescriptor new];
    f.library=[d newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:NULL];
    f.name=@"transfer";
    MTL4ComputePipelineDescriptor *pd=[MTL4ComputePipelineDescriptor new];
    pd.computeFunctionDescriptor=f;
    id<MTLComputePipelineState> p=[compiler newComputePipelineStateWithDescriptor:pd compilerTaskOptions:nil error:NULL];
    id<MTL4CommandQueue> q=[d newMTL4CommandQueue];
    id<MTLSharedEvent> done=[d newSharedEvent];
    CHECK(p && q && done);
    MTL4ArgumentTableDescriptor *td=[MTL4ArgumentTableDescriptor new];
    td.maxTextureBindCount=2;
    id<MTLBuffer> buffers[2]={nil,nil};
    G3RenderGraph graph={.mode=G3RGMixed};
    G3Draw request={.cs=1,.compute_path=G3CSAmbient};
    G3RGDispatch probe={.access={.writes={7},.writeCount=1}};
    CHECK(g3RGPlanDispatch(&graph,&request,&probe,NULL));
    CHECK(probe.groups.width==1 && probe.groups.height==1 && probe.groups.depth==6);
    request.compute_path=G3CSVolume;
    CHECK(g3RGPlanDispatch(&graph,&request,&probe,NULL));
    CHECK(probe.groups.width==8 && probe.groups.height==4 && probe.groups.depth==1);
    request.compute_path=G3CSPrebaked;
    CHECK(!g3RGPlanDispatch(&graph,&request,&probe,NULL));
    uint32_t threads[]={4,8,1};
    CHECK(!g3RGPlanDispatch(&graph,&request,&probe,threads));
    request.compute_path=255;
    CHECK(!g3RGPlanDispatch(&graph,&request,&probe,NULL));
    const unsigned sizes[][2]={{16,8},{4096,248},{64,8},{4096,208},{4096,248}};
    for (unsigned k=0;k<sizeof(sizes)/sizeof(sizes[0]);++k) @autoreleasepool {
        unsigned w=sizes[k][0],h=sizes[k][1],row=w*16;
        id<MTL4ArgumentTable> table=[d newArgumentTableWithDescriptor:td error:NULL];
        id<MTLResidencySet> set=[d newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
        id<MTL4CommandBuffer> cb=[d newCommandBuffer];
        id<MTL4CommandAllocator> allocator=[d newCommandAllocator];
        CHECK(table && set && cb && allocator);
        __attribute__((objc_precise_lifetime)) id<MTLTexture> views[2]={nil,nil};
        for (unsigned i=0;i<2;i++) {
            MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Uint
                width:w height:h mipmapped:NO];
            desc.storageMode=MTLStorageModeShared;
            desc.usage=i ? MTLTextureUsageShaderWrite : MTLTextureUsageShaderRead;
            id<MTLBuffer> prior=buffers[i];
            views[i]=g3TransferView(d,desc,&buffers[i],row);
            CHECK(views[i] && views[i].buffer==buffers[i] && views[i].bufferBytesPerRow==row);
            CHECK(buffers[i].length>=row*h && buffers[i].length<=16*1024*1024);
            if (k>=2) CHECK(prior==buffers[i]);
            [set addAllocation:buffers[i]];
            [table setTexture:views[i].gpuResourceID atIndex:i];
        }
        CHECK(buffers[0]!=buffers[1]);
        uint32_t *src=buffers[0].contents,*dst=buffers[1].contents;
        for (unsigned j=0;j<w*h*4;j++) src[j]=j*2654435761u+k;
        memset(dst,0xcc,buffers[1].length);
        [set commit];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        id<MTL4ComputeCommandEncoder> e=[cb computeCommandEncoder];
        CHECK(e);
        G3RGDispatch work={.access={.reads={1},.writes={2},.readCount=1,.writeCount=1}};
        request.compute_path=k%2 ? G3CSPrebaked : G3CSCopy;
        request.flat[32]=w/8;
        request.flat[33]=h/8;
        request.compute_groups[0]=w/4;
        request.compute_groups[1]=h/8;
        request.compute_groups[2]=1;
        CHECK(g3RGPlanDispatch(&graph,&request,&work,threads) && work.plan.native);
        g3RGEncodeDispatch(e,p,table,&work);
        [e endEncoding];
        [cb endCommandBuffer];
        id<MTL4CommandBuffer> batch[]={cb};
        [q commit:batch count:1];
        [q signalEvent:done value:k+1];
        CHECK([done waitUntilSignaledValue:k+1 timeoutMS:5000]);
        CHECK(!memcmp(src,dst,row*h));
        CHECK(g3RGCommit(&graph,&work.plan,&work.access));
        CHECK(g3RGVerifyOwner(&graph,k,k%2 ? G3RGEmbedded : G3RGCopy));
        CHECK(graph.stats.dispatchNative==k+1 && !graph.used);
        for (NSUInteger j=w*h*4;j<buffers[1].length/4;j++) CHECK(dst[j]==0xccccccccu);
    }
    // Reuse one private image across queued copies and shader reads.
    // No CPU wait until all outputs have been submitted. Every consumer
    // sees a different pattern even when the same scratch address is used.
    enum { Count=12, W=32, H=8 };
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Uint
        width:W height:H mipmapped:NO];
    desc.storageMode=MTLStorageModePrivate;
    desc.usage=MTLTextureUsageShaderRead;
    id<MTLTexture> scratch=[d newTextureWithDescriptor:desc];
    CHECK(scratch);
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    id<MTLTexture> outputs[Count];
    NSMutableArray *live=[NSMutableArray arrayWithObject:scratch];
    id<MTLResidencySet> set=[d newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    CHECK(set);
    [set addAllocation:scratch];
    id<MTL4CommandBuffer> submitted[Count];
    for (unsigned k=0;k<Count;k++) {
        id<MTLTexture> input=[d newTextureWithDescriptor:desc];
        outputs[k]=[d newTextureWithDescriptor:desc];
        id<MTL4ArgumentTable> table=[d newArgumentTableWithDescriptor:td error:NULL];
        id<MTL4CommandAllocator> allocator=[d newCommandAllocator];
        id<MTL4CommandBuffer> cb=[d newCommandBuffer];
        CHECK(input && outputs[k] && allocator && table && cb);
        [live addObjectsFromArray:@[input,outputs[k],allocator,table,cb]];
        [set addAllocation:input];
        [set addAllocation:outputs[k]];
        uint32_t pattern[W*H*4];
        for (unsigned j=0;j<W*H*4;j++) pattern[j]=k*65537u+j;
        [input replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:pattern bytesPerRow:W*16];
        [table setTexture:scratch.gpuResourceID atIndex:0];
        [table setTexture:outputs[k].gpuResourceID atIndex:1];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        id<MTL4ComputeCommandEncoder> blit=[cb computeCommandEncoder];
        CHECK(blit);
        orderedCompute(blit);
        [blit copyFromTexture:input sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(W,H,1) toTexture:scratch destinationSlice:0 destinationLevel:0
            destinationOrigin:MTLOriginMake(0,0,0)];
        [blit endEncoding];
        id<MTL4ComputeCommandEncoder> consumer=[cb computeCommandEncoder];
        CHECK(consumer);
        orderedCompute(consumer);
        [consumer setComputePipelineState:p];
        [consumer setArgumentTable:table];
        [consumer dispatchThreadgroups:MTLSizeMake(W/8,H/8,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        [consumer endEncoding];
        [cb endCommandBuffer];
        submitted[k]=cb;
    }
    [set commit];
    [q commit:submitted count:Count];
    [q signalEvent:done value:100];
    CHECK([done waitUntilSignaledValue:100 timeoutMS:5000]);
    CHECK(live.count==1+Count*5);
    for (unsigned k=0;k<Count;k++) {
        uint32_t result[W*H*4];
        [outputs[k] getBytes:result bytesPerRow:W*16 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
        for (unsigned j=0;j<W*H*4;j++) CHECK(result[j]==k*65537u+j);
    }
    return 0;
} }

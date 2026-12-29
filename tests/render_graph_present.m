// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import <QuartzCore/CAMetalLayer.h>
#define G3_PLAY_ASPECT 1
#import "SpatialOutput.h"
#import "QueueOrder.h"
#import "RenderGraphPresent.inc"
#import "PresentPipeline.inc"
#include <assert.h>

// Exercise the exact Screen allocation, binding, rendering and feedback code.
// Keep the physical queues gated while checking concurrent ownership.
static BOOL submit(G3PresentPool *_presentPool,id<MTL4CommandQueue> queue,
                   id<MTLRenderPipelineState> _pipeline,id<MTLTexture> source,id<MTLTexture> target,
                   id<MTLBuffer> uv,id<MTL4FXSpatialScaler> fx,id<CAMetalDrawable> drawable,
                   dispatch_group_t group,G3PresentBatch **used) {
    id<MTLDevice> _device=source.device;
    id<MTLTexture> sampled=fx ? fx.outputTexture : source;
    BOOL spatialPass=fx!=nil;
    struct { G3RGMode mode; } _graph={_presentPool ? G3RGStrict : G3RGReference};
    NSError *__autoreleasing *error=NULL;
#include "PresentEncode.inc"
        assert(!feedback.error);
        dispatch_group_leave(group);
    }];
    *used=storage;
    dispatch_group_enter(group);
    if (drawable) [queue waitForDrawable:drawable];
    [queue commit:&commands count:1 options:options];
    return YES;
}

// Alternate sources through one private MetalFX output on a single queue.
// A subsequent submission must not overwrite it before the display read.
static void spatial(id<MTLDevice> device,id<MTL4CommandQueue> queue,id<MTL4Compiler> compiler,
                    id<MTLRenderPipelineState> pipeline,G3PresentPool *pool) {
    const float crop[]={1,1};
    id<MTLBuffer> uv=[device newBufferWithBytes:crop length:sizeof(crop) options:MTLResourceStorageModeShared];
    enum { W=320,H=180,Count=4 };
    G3PlayExtent extent=g3SpatialExtent(W,H,W*2,H*2);
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                width:W height:H mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget|MTLTextureUsageShaderWrite;
    MTLTextureDescriptor *out=[d copy];
    out.width=extent.width;
    out.height=extent.height;
    id<MTLTexture> target[Count],reference[Count];
    id<MTL4FXSpatialScaler> fx=nil;
    dispatch_group_t group=dispatch_group_create();
    NSMutableData *input=[NSMutableData dataWithLength:4*W*H];
    for (unsigned i=0;i<Count;i++) {
        id<MTLTexture> source=[device newTextureWithDescriptor:d];
        for (unsigned j=0;j<W*H;j++) ((uint32_t *)input.mutableBytes)[j]=0xff000000u|((i+1)<<20)|j;
        [source replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:input.bytes bytesPerRow:4*W];
        id<MTL4FXSpatialScaler> next=g3SpatialScaler(fx,compiler,source,extent,NULL);
        assert(next && (!fx || next==fx));
        fx=next;
        target[i]=[device newTextureWithDescriptor:out];
        reference[i]=[device newTextureWithDescriptor:out];
        G3PresentBatch *batch=nil;
        assert(submit(nil,queue,pipeline,source,reference[i],uv,fx,nil,group,&batch));
        assert(submit(pool,queue,pipeline,source,target[i],uv,fx,nil,group,&batch));
    }
    assert(!dispatch_group_wait(group,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC)));
    NSMutableData *actual=[NSMutableData dataWithLength:4*out.width*out.height],*expected=[actual mutableCopy];
    for (unsigned i=0;i<Count;i++) {
        MTLRegion r=MTLRegionMake2D(0,0,out.width,out.height);
        [reference[i] getBytes:expected.mutableBytes bytesPerRow:4*out.width fromRegion:r mipmapLevel:0];
        [target[i] getBytes:actual.mutableBytes bytesPerRow:4*out.width fromRegion:r mipmapLevel:0];
        assert([actual isEqualToData:expected]);
        assert((((const uint32_t *)actual.bytes)[0]>>20)==(0xff0u| (i+1)));
    }
}

// Use a real layer residency set without opening a window. Read the
// drawable before signaling it, without treating this as display feedback.
static void drawablePixels(id<MTLDevice> device,id<MTL4CommandQueue> queue,
                           id<MTLRenderPipelineState> pipeline,G3PresentPool *pool) {
    enum { W=64,H=32 };
    CAMetalLayer *layer=[CAMetalLayer layer];
    layer.device=device;
    layer.pixelFormat=MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly=NO;
    layer.drawableSize=CGSizeMake(W,H);
    id<CAMetalDrawable> drawable=[layer nextDrawable];
    assert(drawable && layer.residencySet);
    const float crop[]={1,1};
    id<MTLBuffer> uv=[device newBufferWithBytes:crop length:sizeof(crop) options:MTLResourceStorageModeShared];
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:layer.pixelFormat
                                                                                width:W height:H mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=MTLTextureUsageShaderRead;
    id<MTLTexture> source=[device newTextureWithDescriptor:d],output=[device newTextureWithDescriptor:d];
    uint32_t input[W*H],actual[W*H];
    for (unsigned i=0;i<W*H;i++) input[i]=0xff102000u|i;
    [source replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:input bytesPerRow:4*W];
    dispatch_group_t group=dispatch_group_create();
    G3PresentBatch *batch=nil;
    assert(submit(pool,queue,pipeline,source,drawable.texture,uv,nil,drawable,group,&batch));
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTL4CommandBuffer> read=[device newCommandBuffer];
    id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    [set addAllocation:output];
    [set commit];
    [read beginCommandBufferWithAllocator:allocator];
    [read useResidencySet:set];
    [read useResidencySet:layer.residencySet];
    id<MTL4ComputeCommandEncoder> copy=[read computeCommandEncoder];
    orderedCompute(copy);
    [copy copyFromTexture:drawable.texture toTexture:output];
    [copy endEncoding];
    [read endCommandBuffer];
    MTL4CommitOptions *opt=[MTL4CommitOptions new];
    dispatch_group_enter(group);
    [opt addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        (void)allocator; (void)set; (void)read;
        assert(!feedback.error);
        dispatch_group_leave(group);
    }];
    [queue commit:&read count:1 options:opt];
    [queue signalDrawable:drawable];
    [drawable present];
    assert(!dispatch_group_wait(group,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC)));
    [output getBytes:actual bytesPerRow:4*W fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
    assert(!memcmp(input,actual,sizeof(input)));
}

int main(int argc,const char **argv) {
  @autoreleasepool {
    assert(argc==2 || (argc==3 && !strcmp(argv[2],"spatial")));
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    id<MTL4CommandQueue> queues[]={ [device newMTL4CommandQueue], [device newMTL4CommandQueue] };
    NSError *error=nil;
    NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
    id<MTLLibrary> screen=[device newLibraryWithURL:url error:&error];
    id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
    MTL4RenderPipelineDescriptor *desc=[MTL4RenderPipelineDescriptor new];
    desc.vertexFunctionDescriptor=function(screen,@"g3_screen_vertex");
    desc.fragmentFunctionDescriptor=function(screen,@"g3_screen_fragment");
    desc.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    desc.inputPrimitiveTopology=MTLPrimitiveTopologyClassTriangle;
    id<MTLRenderPipelineState> pipeline=[compiler newRenderPipelineStateWithDescriptor:desc compilerTaskOptions:nil error:&error];
    assert(device && queues[0] && queues[1] && screen && pipeline);
    G3PresentPool *pool=[G3PresentPool new];
    if (argc==3) {
        spatial(device,queues[0],compiler,pipeline,pool);
        spatial(device,queues[1],compiler,pipeline,pool);
        puts("PASS: 8 MetalFX comparisons");
        return 0;
    }
    NSArray *previous=@[];
    unsigned reused=0;
    for (unsigned round=0;round<8;round++) @autoreleasepool {
        enum { Count=5,Max=32 };
        unsigned w=13+round,h=7+round;
        MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                    width:w height:h mipmapped:NO];
        d.storageMode=MTLStorageModeShared;
        d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget|MTLTextureUsagePixelFormatView;
        id<MTLTexture> out[Count],reference[Count],src[Count];
        NSMutableArray *live=[NSMutableArray new];
        dispatch_group_t group=dispatch_group_create();
        id<MTLSharedEvent> gate=[device newSharedEvent];
        assert(gate);
        for (unsigned q=0;q<2;q++) [queues[q] waitForEvent:gate value:1];
        for (unsigned i=0;i<Count;i++) {
            src[i]=[device newTextureWithDescriptor:d];
            out[i]=[device newTextureWithDescriptor:d];
            reference[i]=[device newTextureWithDescriptor:d];
            uint32_t pixels[Max*Max];
            for (unsigned j=0;j<w*h;j++) pixels[j]=0xff000000u | ((i+1)<<16) | (round<<12) | j;
            [src[i] replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:pixels bytesPerRow:4*w];
            id<MTLTexture> alias=[src[i] newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm];
            assert(alias && !g3RGPresentValid(device,src[i],src[i],alias,NO));
            assert(!g3RGPresentValid(device,src[i],alias,out[i],YES));
            assert(!g3RGPresentValid(device,src[i],out[i],out[i],YES));
            assert(g3RGPresentValid(device,src[i],reference[i],out[i],YES));
            float crop[]={i&1 ? 0.5f : 1,round&1 ? 0.75f : 1};
            id<MTLBuffer> uv=[device newBufferWithBytes:crop length:sizeof(crop) options:MTLResourceStorageModeShared];
            G3PresentBatch *batch=nil;
            id<MTL4CommandQueue> queue=queues[(i+round)%2];
            assert(submit(nil,queue,pipeline,src[i],reference[i],uv,nil,nil,group,&batch) && !batch);
            assert(submit(pool,queue,pipeline,src[i],out[i],uv,nil,nil,group,&batch) && batch);
            assert(![live containsObject:batch] && batch->resources.allocationCount==3);
            reused+=[previous containsObject:batch];
            [live addObject:batch];
        }
        assert(![pool take]);
        gate.signaledValue=1;
        assert(!dispatch_group_wait(group,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC)));
        for (unsigned i=0;i<Count;i++) {
            uint32_t actual[Max*Max],expected[Max*Max];
            MTLRegion region=MTLRegionMake2D(0,0,w,h);
            [out[i] getBytes:actual bytesPerRow:4*w fromRegion:region mipmapLevel:0];
            [reference[i] getBytes:expected bytesPerRow:4*w fromRegion:region mipmapLevel:0];
            assert(!memcmp(expected,actual,4*w*h));
            assert((actual[0]>>16)==(0xff00u| (i+1)));
            G3PresentBatch *batch=live[i];
            assert(batch->resources.allocationCount==0);
        }
        previous=live;
    }
    assert(reused==21);
    drawablePixels(device,queues[0],pipeline,pool);
    puts("PASS: 40 presentation comparisons, 21 reused batches, drawable readback");
  }
}

// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import "QueueOrder.h"
#include <assert.h>
#include <stdio.h>

int main(int argc,char **argv) { @autoreleasepool {
    assert(argc==2);
    id<MTLDevice> dev=MTLCreateSystemDefaultDevice();
    NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
    id<MTLLibrary> lib=[dev newLibraryWithURL:url error:NULL];
    id<MTL4Compiler> compiler=[dev newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:NULL];
    id<MTLResidencySet> set=[dev newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    id<MTL4CommandQueue> queue=[dev newMTL4CommandQueue];
    id<MTL4CommandAllocator> allocator=[dev newCommandAllocator];
    id<MTL4CommandBuffer> cmd=[dev newCommandBuffer];
    [cmd beginCommandBufferWithAllocator:allocator];
    [cmd useResidencySet:set];
    enum { W=256, N=W*W };
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB
                                                        width:W height:W mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
    d.storageMode=MTLStorageModeShared;
    id<MTLTexture> fused=[dev newTextureWithDescriptor:d],reference=[dev newTextureWithDescriptor:d];
    static uint8_t after[N][4],separate[N][4];
    MTLRegion full=MTLRegionMake2D(0,0,W,W);
    d.textureType=MTLTextureType2DMultisample;
    d.sampleCount=2;
    d.storageMode=MTLStorageModePrivate;
    id<MTLTexture> ms=[dev newTextureWithDescriptor:d];
    for (id texture in @[ms,fused,reference]) [set addAllocation:texture];

    MTL4LibraryFunctionDescriptor *vs=[MTL4LibraryFunctionDescriptor new],*fs=[MTL4LibraryFunctionDescriptor new];
    vs.library=fs.library=lib;
    vs.name=@"vs";
    fs.name=@"samplePair";
    MTL4RenderPipelineDescriptor *p=[MTL4RenderPipelineDescriptor new];
    p.vertexFunctionDescriptor=vs;
    p.fragmentFunctionDescriptor=fs;
    p.rasterSampleCount=2;
    p.colorAttachments[0].pixelFormat=ms.pixelFormat;
    p.inputPrimitiveTopology=MTLPrimitiveTopologyClassTriangle;
    __attribute__((objc_precise_lifetime)) id<MTLRenderPipelineState> pipeline=
        [compiler newRenderPipelineStateWithDescriptor:p compilerTaskOptions:nil error:NULL];
    assert(pipeline);
    // The first pass has no resolve target. Once a target is attached,
    // Metal requires the encoder to finish with a resolve action.
    for (unsigned i=0;i<3;++i) {
        MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
        MTLRenderPassColorAttachmentDescriptor *a=pass.colorAttachments[0];
        a.texture=ms;
        a.resolveTexture=i==2 ? reference : i ? fused : nil;
        a.loadAction=i ? MTLLoadActionLoad : MTLLoadActionClear;
        a.storeAction=i ? MTLStoreActionStoreAndMultisampleResolve : MTLStoreActionStore;
        id<MTL4RenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
        assert(enc);
        g3OrderDraw(enc,NO);
        if (i!=2) {
            [enc setRenderPipelineState:pipeline];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        }
        [enc endEncoding];
    }
    [set commit];
    [cmd endCommandBuffer];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    MTL4CommitOptions *options=[MTL4CommitOptions new];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        assert(!feedback.error);
        dispatch_semaphore_signal(done);
    }];
    id<MTL4CommandBuffer> batch[]={cmd};
    [queue commit:batch count:1 options:options];
    assert(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC)));
    [fused getBytes:after bytesPerRow:4*W fromRegion:full mipmapLevel:0];
    [reference getBytes:separate bytesPerRow:4*W fromRegion:full mipmapLevel:0];
    assert(!memcmp(after,separate,sizeof after));
    assert(after[0][3]==0 && after[N-1][3]==255 && after[255][3]>=127 && after[255][3]<=128);
    assert(after[0][0]>127 && after[0][0]<255);
    puts("PASS: 65536 pairs, sRGB store and resolve after a pass split");
} }

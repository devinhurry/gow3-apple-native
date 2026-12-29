// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import "QueueOrder.h"
#include "GuestAux.h"
#include <assert.h>
#include <stdio.h>

static void exercise(const char *path,unsigned samples) { @autoreleasepool {
    id<MTLDevice> dev=MTLCreateSystemDefaultDevice();
    NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
    id<MTLLibrary> lib=[dev newLibraryWithURL:url error:NULL];
    id<MTL4Compiler> compiler=[dev newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:NULL];
    id<MTLResidencySet> set=[dev newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    id<MTL4CommandQueue> queue=[dev newMTL4CommandQueue];
    id<MTL4CommandAllocator> allocator=[dev newCommandAllocator];
    id<MTL4CommandBuffer> cmd=[dev newCommandBuffer];
    [cmd beginCommandBufferWithAllocator:allocator];
    [cmd useResidencySet:set];
    enum { W=256, Row=4*W };
    id<MTLTexture> (^texture)(MTLPixelFormat,unsigned)=^id<MTLTexture>(MTLPixelFormat format,unsigned count) {
        MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                           width:W height:1 mipmapped:NO];
        if (count==2) {
            d.textureType=MTLTextureType2DMultisample;
            d.sampleCount=2;
        }
        d.storageMode=MTLStorageModePrivate;
        d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget|MTLTextureUsagePixelFormatView;
        id<MTLTexture> t=[dev newTextureWithDescriptor:d];
        assert(t);
        [set addAllocation:t];
        return t;
    };
    id<MTLTexture> src=texture(MTLPixelFormatDepth32Float_Stencil8,samples);
    id<MTLTexture> mask=[src newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8];
    id<MTLTexture> z=texture(MTLPixelFormatDepth32Float_Stencil8,1);
    id<MTLBuffer> data=[dev newBufferWithLength:8*Row options:MTLResourceStorageModeShared];
    [set addAllocation:data];
    uint8_t *bytes=data.contents;
    assert(mask && bytes && g3GuestDimensions((G3GuestAux *)bytes,W,1,2*W,2));
    // Identity inverse projection, translation by 0.25 along X in the
    // previous frame. The encoded velocity saturates at positive one.
    const float motion[36]={1.f/(2*W),.5f,0,0,
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1,
        1,0,0,0, 0,1,0,0, 0,0,1,0, .25f,0,0,1};
    const float linear[4]={0,0,1.5f,3};
    memcpy(bytes+Row,motion,sizeof motion);
    memcpy(bytes+Row+256,linear,sizeof linear);
    __attribute__((objc_precise_lifetime)) NSMutableArray *keep=[NSMutableArray arrayWithObjects:mask,allocator,nil];
    if (samples==1) {
        for (unsigned x=0;x<W;++x) {
            ((float *)(bytes+2*Row))[x]=.25f;
            bytes[3*Row+x]=x;
        }
        id<MTL4ComputeCommandEncoder> upload=[cmd computeCommandEncoder];
        for (unsigned i=0;i<2;++i)
            [upload copyFromBuffer:data sourceOffset:(2+i)*Row sourceBytesPerRow:Row sourceBytesPerImage:Row
                  sourceSize:MTLSizeMake(W,1,1) toTexture:src destinationSlice:0 destinationLevel:0
                  destinationOrigin:MTLOriginMake(0,0,0)
                  options:i ? MTLBlitOptionStencilFromDepthStencil : MTLBlitOptionDepthFromDepthStencil];
        [upload endEncoding];
    } else {
        // Only sample 0 receives the per-pixel stencil and depth. Sample 1
        // keeps the clear values so a resolve, average or wrong index fails.
        MTL4LibraryFunctionDescriptor *vs=[MTL4LibraryFunctionDescriptor new],*fs=[MTL4LibraryFunctionDescriptor new];
        vs.library=fs.library=lib;
        vs.name=@"vs";
        fs.name=@"sampleZero";
        MTL4RenderPipelineDescriptor *p=[MTL4RenderPipelineDescriptor new];
        p.vertexFunctionDescriptor=vs;
        p.fragmentFunctionDescriptor=fs;
        p.rasterSampleCount=2;
        p.inputPrimitiveTopology=MTLPrimitiveTopologyClassTriangle;
        id<MTLRenderPipelineState> init=[compiler newRenderPipelineStateWithDescriptor:p compilerTaskOptions:nil error:NULL];
        MTLDepthStencilDescriptor *ds=[MTLDepthStencilDescriptor new];
        ds.depthWriteEnabled=YES;
        ds.depthCompareFunction=MTLCompareFunctionAlways;
        MTLStencilDescriptor *st=[MTLStencilDescriptor new];
        st.stencilCompareFunction=MTLCompareFunctionAlways;
        st.depthStencilPassOperation=MTLStencilOperationReplace;
        ds.frontFaceStencil=ds.backFaceStencil=st;
        id<MTLDepthStencilState> state=[dev newDepthStencilStateWithDescriptor:ds];
        assert(state && init);
        [keep addObject:init];
        [keep addObject:state];
        MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
        pass.depthAttachment.texture=pass.stencilAttachment.texture=src;
        pass.depthAttachment.loadAction=pass.stencilAttachment.loadAction=MTLLoadActionClear;
        pass.depthAttachment.clearDepth=.75;
        pass.stencilAttachment.clearStencil=0;
        pass.depthAttachment.storeAction=pass.stencilAttachment.storeAction=MTLStoreActionStore;
        id<MTL4RenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
        g3OrderDraw(enc,NO);
        [enc setRenderPipelineState:init];
        [enc setDepthStencilState:state];
        for (unsigned x=0;x<W;++x) {
            [enc setScissorRect:(MTLScissorRect){x,0,1,1}];
            [enc setStencilReferenceValue:x];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        }
        [enc endEncoding];
        // Copy both planes the same way as a fixed replay snapshot.
        id<MTLTexture> saved=texture(MTLPixelFormatDepth32Float_Stencil8,2);
        id<MTL4ComputeCommandEncoder> blit=[cmd computeCommandEncoder];
        orderedCompute(blit);
        [blit copyFromTexture:src toTexture:saved];
        [blit endEncoding];
        src=saved;
        mask=[src newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8];
        [keep addObject:mask];
    }
    MTLSamplerDescriptor *sd=[MTLSamplerDescriptor new];
    sd.supportArgumentBuffers=YES;
    sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterNearest;
    __attribute__((objc_precise_lifetime)) id<MTLSamplerState> point=[dev newSamplerStateWithDescriptor:sd];
    MTLDepthStencilDescriptor *ds=[MTLDepthStencilDescriptor new];
    ds.depthWriteEnabled=YES;
    ds.depthCompareFunction=MTLCompareFunctionAlways;
    __attribute__((objc_precise_lifetime)) id<MTLDepthStencilState> write=[dev newDepthStencilStateWithDescriptor:ds];
    for (unsigned i=0;i<2;++i) {
        id<MTLTexture> color=texture(i ? MTLPixelFormatR32Float : MTLPixelFormatBGRA8Unorm,1);
        MTL4LibraryFunctionDescriptor *vs=[MTL4LibraryFunctionDescriptor new],*fs=[MTL4LibraryFunctionDescriptor new];
        vs.library=fs.library=lib;
        vs.name=@"vs";
        fs.name=samples==2 ? (i ? @"g3_linear_from_msaa" : @"g3_motion_from_msaa")
                           : (i ? @"g3_linear_from_depth" : @"g3_motion_from_depth");
        MTL4RenderPipelineDescriptor *p=[MTL4RenderPipelineDescriptor new];
        p.vertexFunctionDescriptor=vs;
        p.fragmentFunctionDescriptor=fs;
        p.colorAttachments[0].pixelFormat=color.pixelFormat;
        p.inputPrimitiveTopology=MTLPrimitiveTopologyClassTriangle;
        id<MTLRenderPipelineState> pipeline=[compiler newRenderPipelineStateWithDescriptor:p compilerTaskOptions:nil error:NULL];
        MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
        layout.maxBufferBindCount=3;
        layout.maxTextureBindCount=layout.maxSamplerStateBindCount=2;
        id<MTL4ArgumentTable> args=[dev newArgumentTableWithDescriptor:layout error:NULL];
        [args setAddress:data.gpuAddress atIndex:0];
        [args setAddress:data.gpuAddress+Row+i*256 atIndex:2];
        [args setTexture:src.gpuResourceID atIndex:0];
        [args setTexture:mask.gpuResourceID atIndex:1];
        [args setSamplerState:point.gpuResourceID atIndex:0];
        [args setSamplerState:point.gpuResourceID atIndex:1];
        [keep addObject:args];
        [keep addObject:pipeline];
        MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
        pass.colorAttachments[0].texture=color;
        pass.depthAttachment.texture=pass.stencilAttachment.texture=z;
        pass.depthAttachment.storeAction=pass.colorAttachments[0].storeAction=MTLStoreActionStore;
        id<MTL4RenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
        g3OrderDraw(enc,NO);
        [enc setRenderPipelineState:pipeline];
        [enc setDepthStencilState:write];
        [enc setArgumentTable:args atStages:MTLRenderStageFragment];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        id<MTL4ComputeCommandEncoder> copy=[cmd computeCommandEncoder];
        orderedCompute(copy);
        for (unsigned k=0;k<2;++k)
            [copy copyFromTexture:k ? z : color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                       sourceSize:MTLSizeMake(W,1,1) toBuffer:data destinationOffset:(4+2*i+k)*Row
               destinationBytesPerRow:Row destinationBytesPerImage:Row
                       options:k ? MTLBlitOptionDepthFromDepthStencil : MTLBlitOptionNone];
        [copy endEncoding];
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
    for (unsigned x=0;x<W;++x) {
        assert(((uint32_t *)(bytes+4*Row))[x]==0xffff80ffu);
        assert(((float *)(bytes+5*Row))[x]==(x>=128 ? .25f : 1.f));
        assert(((float *)(bytes+6*Row))[x]==1.5f);
        assert(((float *)(bytes+7*Row))[x]==.25f);
    }
    printf("PASS: %ux 256 stencil values, motion, scaled UVs and linear depth\n",samples);
} }

int main(int argc,char **argv) {
    assert(argc==2);
    exercise(argv[1],1);
    exercise(argv[1],2);
}

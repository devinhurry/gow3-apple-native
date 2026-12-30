// SPDX-License-Identifier: GPL-2.0-or-later
// Mac diagnostic only. This file runs on the recorder after rec_drain.
// A materializes the clear and reloads both planes. B replays the
// original geometry encoder. Do not copy color, visibility or resolve
// attachments to the extra pass, and preserve all late store decisions.
static MTL4RenderPassDescriptor *fixedSeparateClear(MTL4RenderPassDescriptor *pass) {
    id<MTLTexture> z=pass.depthAttachment.texture;
    FIXED_REQUIRE(z && z==pass.stencilAttachment.texture &&
                  z.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 &&
                  !pass.depthAttachment.level && !pass.depthAttachment.slice &&
                  !pass.stencilAttachment.level && !pass.stencilAttachment.slice &&
                  pass.depthAttachment.loadAction==MTLLoadActionClear &&
                  pass.stencilAttachment.loadAction==MTLLoadActionClear &&
                  pass.depthAttachment.storeAction==MTLStoreActionUnknown &&
                  pass.stencilAttachment.storeAction==MTLStoreActionUnknown);
    MTL4RenderPassDescriptor *clear=[MTL4RenderPassDescriptor new];
    clear.depthAttachment.texture=clear.stencilAttachment.texture=z;
    clear.depthAttachment.clearDepth=pass.depthAttachment.clearDepth;
    clear.stencilAttachment.clearStencil=pass.stencilAttachment.clearStencil;
    clear.depthAttachment.loadAction=clear.stencilAttachment.loadAction=MTLLoadActionClear;
    clear.depthAttachment.storeAction=clear.stencilAttachment.storeAction=MTLStoreActionStore;
    id<MTL4RenderCommandEncoder> enc=[g_rx_cb renderCommandEncoderWithDescriptor:clear];
    FIXED_REQUIRE(enc);
    orderedRender(enc);
    [enc endEncoding];
    MTL4RenderPassDescriptor *next=[pass copy];
    next.depthAttachment.loadAction=next.stencilAttachment.loadAction=MTLLoadActionLoad;
    FIXED_REQUIRE(next && pass.depthAttachment.loadAction==MTLLoadActionClear &&
                  pass.stencilAttachment.loadAction==MTLLoadActionClear);
    return next;
}

// Inspect the outputs of each marked pass before the next pass can
// overwrite the allocation. The two instrumented replays are untimed.
static void fixedReadClear(id<MTLTexture> z,id<MTLResidencySet> set,NSMutableArray *outputs) {
    static id<MTLComputePipelineState> pipelines[2];
    static dispatch_once_t once;
    dispatch_once(&once,^{
        const char *path=getenv("G3_FIXED_CLEAR_LIBRARY");
        FIXED_REQUIRE(path && *path);
        id<MTLDevice> dev=g_q4.device;
        NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        id<MTLLibrary> library=[dev newLibraryWithURL:url error:NULL];
        id<MTL4Compiler> compiler=[dev newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:NULL];
        FIXED_REQUIRE(compiler && library);
        for (unsigned i=0;i<2;i++) {
            MTL4LibraryFunctionDescriptor *fn=[MTL4LibraryFunctionDescriptor new];
            fn.library=library;
            fn.name=i ? @"inspectDouble" : @"inspectSingle";
            MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];
            desc.computeFunctionDescriptor=fn;
            pipelines[i]=[compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:nil error:NULL];
            FIXED_REQUIRE(pipelines[i]);
        }
    });
    FIXED_REQUIRE(z.device==g_q4.device && (z.sampleCount==1 || z.sampleCount==2) &&
                  (z.usage&MTLTextureUsageShaderRead) && z.pixelFormat==MTLPixelFormatDepth32Float_Stencil8);
    id<MTLTexture> mask=[z newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8];
    NSUInteger bytes=z.width*z.height*z.sampleCount*8;
    id<MTLBuffer> out=[z.device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=1;
    layout.maxTextureBindCount=2;
    id<MTL4ArgumentTable> args=[z.device newArgumentTableWithDescriptor:layout error:NULL];
    FIXED_REQUIRE(mask && out && args);
    [set addAllocation:out];
    [args setTexture:z.gpuResourceID atIndex:0];
    [args setTexture:mask.gpuResourceID atIndex:1];
    [args setAddress:out.gpuAddress atIndex:0];
    [fixedFrame->recordObjects addObjectsFromArray:@[mask,args]];
    [outputs addObject:out];
    id<MTL4ComputeCommandEncoder> enc=[g_rx_cb computeCommandEncoder];
    FIXED_REQUIRE(enc);
    orderedCompute(enc);
    [enc setComputePipelineState:pipelines[z.sampleCount-1]];
    [enc setArgumentTable:args];
    [enc dispatchThreads:MTLSizeMake(z.width,z.height,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    [enc endEncoding];
}

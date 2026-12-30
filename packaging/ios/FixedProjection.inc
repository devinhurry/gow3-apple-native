// SPDX-License-Identifier: GPL-2.0-or-later
// The marker is emitted only where the live queue asked for a long-pass
// split and the graph kept a single depth-only encoder. Snapshot the
// encoder state indices on the recorder thread, before the next draw.
uint64_t g3FixedProjectionKey(void) {
    return fixedFrame ? fixedFrame->projectionKey : 0;
}

void g3FixedProjectionSplit(id<MTL4CommandBuffer> commands,unsigned draws,uint64_t key) {
    if (!fixedFrame->projectionSplits) return;
    FIXED_REQUIRE(key && !fixedFrame->projectionKey);
    fixedFrame->projectionKey=key;
    rec_cb_block(commands,^(id<MTL4CommandBuffer> cb) {
        G3FixedFrame *f=fixedFrame;
        const rec_t *calls=f->calls.bytes;
        NSUInteger n=f->calls.length/sizeof(rec_t),begin=n;
        FIXED_REQUIRE(cb==g_rx_cb && g_rx_enc && draws && n && ![f->projectionSplits containsIndex:n]);
        unsigned count=0;
        // Save only the last value of each dynamic state. Both tables
        // already contain the prefix's bindings at this point in replay.
        NSUInteger state[RO_R_BLEND+1]={0};
        while (begin && calls[begin-1].op!=RO_RE_BEGIN) {
            --begin;
            rec_t r=calls[begin];
            unsigned op=r.op;
            if (op==RO_R_TABLE) {
                FIXED_REQUIRE(r.a[1]==MTLRenderStageVertex || r.a[1]==MTLRenderStageFragment);
                op=r.a[1]==MTLRenderStageVertex ? 0 : 1;
            } else if (op==RO_R_DRAW_IDX || op==RO_R_DRAW || op==RO_R_DRAW_INST) {
                ++count;
                continue;
            } else if (op==RO_BAR_QUEUE || op==G3Bindings || op==RO_LABEL ||
                       (op>=RO_T_ADDR && op<=RO_T_RESOURCE)) continue;
            else FIXED_REQUIRE(op>=RO_R_PSO && op<=RO_R_BLEND);
            if (!state[op]) state[op]=begin;
        }
        FIXED_REQUIRE(begin && count==draws && state[0] && state[1] && state[RO_R_PSO] && state[RO_R_DSS]);
        MTL4RenderPassDescriptor *pass=rec_id(calls[begin-1].a[0]);
        id<MTLTexture> z=pass.depthAttachment.texture;
        FIXED_REQUIRE(z && !pass.colorAttachments[0].texture && !pass.colorAttachments[1].texture &&
            !pass.visibilityResultBuffer && z==pass.stencilAttachment.texture &&
            z.textureType==MTLTextureType2D && z.width==2048 && z.height==2048 &&
            z.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 && z.sampleCount==1 &&
            pass.depthAttachment.loadAction==MTLLoadActionClear && pass.stencilAttachment.loadAction==MTLLoadActionClear &&
            pass.depthAttachment.storeAction==MTLStoreActionUnknown && pass.stencilAttachment.storeAction==MTLStoreActionUnknown);
        NSMutableData *restore=[NSMutableData data];
        for (unsigned j=0;j<=RO_R_BLEND;++j) if (state[j])
            [restore appendBytes:&calls[state[j]] length:sizeof(rec_t)];
        f->projectionState[@(n)]=restore;
        [f->projectionSplits addIndex:n];
        FIXED_REQUIRE(!f->projectionPending);
        FIXED_REQUIRE((uintptr_t)(__bridge void *)z==key && !z.parentTexture && !z.buffer && [[f->lastWrite objectForKey:z] unsignedIntegerValue]==begin);
        f->projectionPending=z;
        f->projectionWriter=begin;
        f->projectionPrefix+=draws;
    });
}

// A stores the folded clear's two planes and loads only depth, matching
// the normal depth-only continuation. Keep all real command buffers and
// original draw/table updates. This isolates attachment traffic from CPU
// queue scheduling. B replays the unmodified encoder.
static void fixedSplitProjection(MTL4RenderPassDescriptor *pass,NSData *state) {
    FIXED_REQUIRE(g_rx_enc && state.length);
    [g_rx_enc setDepthStoreAction:MTLStoreActionStore];
    [g_rx_enc setStencilStoreAction:MTLStoreActionStore];
    [g_rx_enc endEncoding];
    MTL4RenderPassDescriptor *next=[pass copy];
    next.depthAttachment.loadAction=MTLLoadActionLoad;
    next.stencilAttachment.texture=nil;
    next.stencilAttachment.loadAction=MTLLoadActionDontCare;
    next.stencilAttachment.storeAction=MTLStoreActionDontCare;
    g_rx_enc=[(id<MTL4CommandBuffer>)g_rx_cb renderCommandEncoderWithDescriptor:next];
    FIXED_REQUIRE(g_rx_enc);
    g3OrderDraw(g_rx_enc,YES);
    const rec_t *records=state.bytes;
    for (NSUInteger i=0;i<state.length/sizeof(rec_t);++i) {
        rec_t r=records[i];
        rec_exec(&r);
    }
}

// Record the first real reader and its color owner. Both are still
// live here. A missing or overwritten projection is not a comparison.
void g3FixedProjectionUse(id<MTL4CommandBuffer> commands,id<MTLTexture> depth,id<MTLTexture> color) {
    FIXED_REQUIRE(depth && (uintptr_t)(__bridge void *)depth==fixedFrame->projectionKey);
    fixedFrame->projectionKey=0;
    rec_cb_block(commands,^(id<MTL4CommandBuffer> cb) {
        G3FixedFrame *f=fixedFrame;
        FIXED_REQUIRE(cb==g_rx_cb && g_rx_enc && depth==f->projectionPending &&
                      [[f->lastWrite objectForKey:depth] unsignedIntegerValue]==f->projectionWriter);
        const rec_t *calls=f->calls.bytes;
        NSUInteger n=f->calls.length/sizeof(rec_t);
        while (n && calls[n-1].op!=RO_RE_BEGIN) {
            FIXED_REQUIRE(calls[n-1].op!=RO_END && calls[n-1].op!=RO_COMMIT);
            --n;
        }
        FIXED_REQUIRE(n && ![f->projectionUses containsIndex:n-1]);
        MTL4RenderPassDescriptor *pass=rec_id(calls[n-1].a[0]);
        MTLRenderPassColorAttachmentDescriptor *a=pass.colorAttachments[0];
        FIXED_REQUIRE(color && a.texture==color && !a.level && !a.slice && !pass.colorAttachments[1].texture &&
            a.loadAction==MTLLoadActionLoad && a.storeAction==MTLStoreActionStore &&
            color.pixelFormat==MTLPixelFormatBGRA8Unorm && color.width==1280 && color.height==720 &&
            color.sampleCount==f->projectionSamples && (color.usage&MTLTextureUsageShaderRead));
        [f->projectionUses addIndex:n-1];
        f->projectionPending=nil;
        f->projectionWriter=0;
    });
}

static void fixedProjectionRead(id<MTL4CommandBuffer> cb,id<MTLTexture> color,
                                id<MTLResidencySet> set,NSMutableArray *outputs) {
    G3FixedFrame *f=fixedFrame;
    const NSUInteger bytes=1280*720*4;
    BOOL ms=f->projectionSamples==2;
    id<MTLBuffer> b=[color.device newBufferWithLength:ms ? 4*bytes : bytes options:MTLResourceStorageModeShared];
    FIXED_REQUIRE(b);
    [outputs addObject:b];
    [set addAllocation:b];
    id<MTL4ComputeCommandEncoder> read=[cb computeCommandEncoder];
    FIXED_REQUIRE(read);
    orderedCompute(read);
    if (ms) {
        FIXED_REQUIRE(color.textureType==MTLTextureType2DMultisample);
        fixedSampleProbe(f,color,"G3_FIXED_PROJECTION_LIBRARY");
        memset((uint8_t *)b.contents+2*bytes,0,2*bytes);
        [f->alphaTable setAddress:b.gpuAddress atIndex:0];
        [read setComputePipelineState:f->alphaProbe];
        [read setArgumentTable:f->alphaTable];
        [read dispatchThreads:MTLSizeMake(1280,720,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    } else {
        FIXED_REQUIRE(color.textureType==MTLTextureType2D);
        [read copyFromTexture:color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(1280,720,1) toBuffer:b destinationOffset:0
            destinationBytesPerRow:5120 destinationBytesPerImage:bytes];
    }
    [read endEncoding];
}

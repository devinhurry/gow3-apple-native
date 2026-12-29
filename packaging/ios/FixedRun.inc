// SPDX-License-Identifier: GPL-2.0-or-later
// Called on the serial PM4 producer. Compute argument tables hold opaque
// GPU addresses, so each dispatch declares its writes at the binding site.
void g3FixedCompute(id<MTL4CommandBuffer> commands,NSArray *outputs,void *arguments,size_t length) {
    if (!fixedFrame) return;
    rec_cb_block(commands,^(id<MTL4CommandBuffer> cb) {
        (void)cb;
        ++fixedFrame->registered;
        for (id output in outputs) fixedWrite(output);
        if (arguments) {
            // Predicate rows are appended AFTER encoding their dispatch.
            // Freeze only once the pass has closed, before the GPU sees it.
            [fixedFrame->pendingArgs addObject:^{
                NSData *original=[NSData dataWithBytes:arguments length:length];
                [fixedFrame->restoreArgs addObject:^{ memcpy(arguments,original.bytes,length); }];
            }];
        }
    });
}

void g3FixedDrawState(BOOL blend,BOOL stencil,const uint32_t *color) {
    if (!fixedFrame->graphControl) return;
    rec_t *r=rec_put(G3FixedState,0);
    r->a[0]=blend;
    r->a[1]=stencil;
    for (unsigned i=0;i<4;i++) r->a[i+2]=color[i];
}

void g3FixedBegin(uint64_t job,uint64_t bytes) {
    static uint64_t anchor;
    static unsigned start,stride,count,groups;
    const char *config=getenv("G3_FIXED_REPLAY");
    if (!config) return;
    FIXED_REQUIRE(!fixedFrame && job);
    if (!anchor) {
        if (job<1900 || bytes<1000000) return;
        char extra;
        FIXED_REQUIRE(sscanf(config,"%u:%u:%u:%u%c",&start,&stride,&count,&groups,&extra)==4);
        FIXED_REQUIRE(start<=1500 && stride && count && count<=720 && groups && groups<=16);
        const char *mode=getenv("G3_FIXED_CONTROL");
        FIXED_REQUIRE(!mode || !strcmp(mode,"isolate") || !strcmp(mode,"verify") || !strcmp(mode,"graph"));
        FIXED_REQUIRE(!!mode!=!!getenv("G3_RAY_LIBRARY"));
        FIXED_REQUIRE(!getenv("G3_RAY_CHECK") && !getenv("DM_NVN_GPUPROF"));
        anchor=job;
        fprintf(stderr,"fixed anchor=%llu start=%u stride=%u count=%u groups=%u\n",job,start,stride,count,groups);
    }
    if (job<anchor+start || (job-anchor-start)%stride || (job-anchor-start)/stride>=count) return;
    rec_drain();
    FIXED_REQUIRE(g3RecordClaimed && !g3MergeEnabled && !g_rx_enc && !g_rx_npend && !g3RecFailed);
    G3FixedFrame *f=[G3FixedFrame new];
    f->job=job;
    const char *control=getenv("G3_FIXED_CONTROL");
    f->graphControl=control && !strcmp(control,"graph");
    f->reuseThrough=UINT64_MAX;
    f->groups=groups;
    f->calls=[NSMutableData data];
    f->resources=[NSMutableArray array];
    f->flightObjects=[NSMutableArray array];
    f->recordObjects=[NSMutableArray array];
    f->written=[NSMutableArray array];
    f->initial=[NSMutableArray array];
    f->pendingArgs=[NSMutableArray array];
    f->restoreArgs=[NSMutableArray array];
    f->seen=[NSHashTable hashTableWithOptions:NSPointerFunctionsObjectPointerPersonality];
    fixedFrame=f;
}

// The scene is still rendered in full. Only the composite samples a
// snapshot, so no blit, CPU wait or extra encoder enters the timed range.
static void fixedSceneBinding(uint64_t *value,unsigned slot,BOOL raw,unsigned *hits) {
    if (*value!=fixedFrame->sceneID) return;
    FIXED_REQUIRE(slot==1 && ++*hits==1);
    if (!raw) *value=fixedFrame->referenceID;
}

static double fixedPlay(BOOL grey,BOOL raw,BOOL restoreState,id<MTLResidencySet> set,
                        unsigned *variants,unsigned *sceneBindings,unsigned *restored,unsigned *split) {
    G3FixedFrame *f=fixedFrame;
    id<MTLDevice> dev=g_q4.device;
    __attribute__((objc_precise_lifetime)) id<MTL4CommandAllocator> allocator=[dev newCommandAllocator];
    id<MTL4CommandBuffer> buffers[128];
    FIXED_REQUIRE(allocator && f->buffers && f->buffers<=128 && !g_rx_enc && !g_rx_npend);
    const rec_t *calls=f->calls.bytes;
    unsigned n=0,changed=0;
    id previous=g_rx_cb;
    g_rx_cb=nil;
    for (NSUInteger i=0;i<f->calls.length/sizeof(rec_t);++i) {
        rec_t r=calls[i];
        if (!g_rx_cb) {
            FIXED_REQUIRE(n<f->buffers);
            id<MTL4CommandBuffer> cb=[dev newCommandBuffer];
            FIXED_REQUIRE(cb);
            [cb beginCommandBufferWithAllocator:allocator];
            [cb useResidencySet:set];
            g_rx_cb=cb;
        }
        if (r.op==RO_COMMIT) {
            FIXED_REQUIRE(!g_rx_enc);
            [(id<MTL4CommandBuffer>)g_rx_cb endCommandBuffer];
            buffers[n++]=g_rx_cb;
            g_rx_cb=nil;
            continue;
        }
        if (r.op==G3FixedState) {
            FIXED_REQUIRE(f->graphControl && g_rx_enc);
            if (restoreState) {
                if (r.a[0]) {
                    rec_t color={.op=RO_R_BLEND,.a={r.a[2],r.a[3],r.a[4],r.a[5]}};
                    rec_exec(&color);
                }
                if (r.a[1]) {
                    // The original dynamic references are both zero when
                    // DB_STENCIL_CONTROL is disabled.
                    rec_t stencil={.op=RO_R_SREF};
                    rec_exec(&stencil);
                }
                *restored+=r.a[0]+r.a[1];
            }
            continue;
        }
        if (restoreState && r.op==RO_R_TABLE && r.a[1]==(MTLRenderStageVertex|MTLRenderStageFragment)) {
            rec_t vertex=r;
            vertex.a[1]=MTLRenderStageVertex;
            rec_exec(&vertex);
            r.a[1]=MTLRenderStageFragment;
            ++*split;
        }
        if (r.op==RO_R_PSO) {
            id alt=objc_getAssociatedObject(rec_id(r.a[0]),&fixedVariantKey);
            if (alt) {
                ++changed;
                if (grey) r.a[0]=(uintptr_t)(__bridge void *)alt;
            }
        }
        if (r.op==RO_T_TEX) fixedSceneBinding(&r.a[1],(unsigned)r.a[2],raw,sceneBindings);
        if (r.op==G3Bindings) {
            for (unsigned k=0;k<r.a[1];++k) {
                uint64_t key=r.a[2+2*k];
                if ((key&3)==G3BindTextureID) fixedSceneBinding(&r.a[3+2*k],(unsigned)(key>>2),raw,sceneBindings);
            }
        }
        rec_exec(&r);
        if (r.op==RO_RE_BEGIN || r.op==RO_CE_BEGIN) FIXED_REQUIRE(g_rx_enc);
    }
    FIXED_REQUIRE(!g_rx_cb && !g_rx_enc && n==f->buffers);
    g_rx_cb=previous;
    *variants=changed;
    // Keep the logical Metal command buffer boundaries. One physical
    // commit gives a single GPUStartTime..GPUEndTime for the entire frame.
    fixedCopy(f->initial,YES,nil);
    for (dispatch_block_t restore in f->restoreArgs) restore();
    double ms=fixedSubmit(buffers,n);
    FIXED_REQUIRE(ms>0 && ms<1000);
    return ms;
}

static void fixedFinish(id<MTLResidencySet> arena) {
    G3FixedFrame *f=fixedFrame;
    FIXED_REQUIRE(f && f->buffers && !g3RecFailed && f->dispatches==f->registered && f->initial.count==f->written.count);
    FIXED_REQUIRE(f->video && f->video.width==1280 && f->video.height==720 &&
                  (f->video.pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB || f->video.pixelFormat==MTLPixelFormatBGRA8Unorm));
    FIXED_REQUIRE([f->seen containsObject:f->video] && f->draws && f->passes);
    id<MTLDevice> dev=g_q4.device;
    __attribute__((objc_precise_lifetime)) id<MTLResidencySet> set=[dev newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:NULL];
    FIXED_REQUIRE(set);
    for (id r in f->resources) [set addAllocation:r];
    for (id r in arena.allAllocations) [set addAllocation:r];
    for (id r in f->written) [set addAllocation:r];
    [set commit];
    NSMutableArray *live=[NSMutableArray array];
    fixedCopy(live,NO,nil);
    id<MTLTexture> root=f->scene.parentTexture ?: f->scene;
    FIXED_REQUIRE(root && !root.parentTexture && root!=f->video && root.width==1280 && root.height==720);
    NSUInteger index=[f->written indexOfObjectIdenticalTo:root];
    FIXED_REQUIRE(index!=NSNotFound);
    id<MTLTexture> snapshot=live[index];
    f->sceneView=[snapshot newTextureViewWithPixelFormat:f->scene.pixelFormat textureType:MTLTextureType2D
                                                levels:NSMakeRange(0,1) slices:NSMakeRange(0,1) swizzle:f->scene.swizzle];
    FIXED_REQUIRE(f->sceneView);
    f->referenceID=f->sceneView.gpuResourceID._impl;
    FIXED_REQUIRE(f->referenceID && f->sceneID && f->referenceID!=f->sceneID);
    [set addAllocation:snapshot];
    [set commit];
    NSUInteger bytes=5120*720;
    id<MTLBuffer> reference=[dev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    id<MTLBuffer> readback=[dev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    FIXED_REQUIRE(reference && readback);
    fixedCopy(nil,NO,reference);
    uint32_t *pixel=reference.contents;
    NSUInteger j=1;
    while (j<bytes/4 && pixel[j]==pixel[0]) ++j;
    FIXED_REQUIRE(j<bytes/4);
    unsigned variants=0,binds=0;
    const char *mode=getenv("G3_FIXED_CONTROL");
    BOOL isolate=mode && !strcmp(mode,"isolate");
    NSMutableData *first=isolate ? [NSMutableData dataWithLength:bytes] : nil;
    fprintf(stderr,"fixed frame=%llu commands=%lu buffers=%u passes=%u draws=%u dispatches=%u writes=%lu\n",
            f->job,f->calls.length/sizeof(rec_t),f->buffers,f->passes,f->draws,f->dispatches,f->written.count);
    for (unsigned i=0;i<2+4*f->groups;++i) @autoreleasepool {
        unsigned step=i-2;
        BOOL raw=isolate && !(i&1);
        BOOL grey=!mode && (i<2 ? i==1 : ((step%4==1 || step%4==2) ^ ((step/4)&1)));
        unsigned changed=0,sceneBindings=0;
        BOOL restore=f->graphControl && (i<2 ? i==1 : ((step%4==1 || step%4==2) ^ ((step/4)&1)));
        unsigned restored=0,split=0;
        double ms=fixedPlay(grey,raw,restore,set,&changed,&sceneBindings,&restored,&split);
        if (f->graphControl) {
            FIXED_REQUIRE(restore ? restored>0 : !restored && !split);
            fprintf(stderr,"fixed graph=%llu index=%u state=%u tables=%u\n",f->job,i,restored,split);
        }
        if (!i) { variants=changed; binds=sceneBindings; }
        FIXED_REQUIRE(variants==changed && binds==sceneBindings && binds==1);
        fixedCopy(nil,NO,readback);
        uint32_t *other=readback.contents;
        if (raw) {
            if (!i) memcpy(first.mutableBytes,other,bytes);
            const uint32_t *base=first.bytes;
            unsigned diff=0,liveDiff=0;
            for (unsigned k=0;k<bytes/4;k++) {
                diff+=base[k]!=other[k];
                liveDiff+=pixel[k]!=other[k];
            }
            fprintf(stderr,"fixed raw=%llu index=%u repeat=%u live=%u\n",f->job,i,diff,liveDiff);
            continue;
        }
        if (memcmp(pixel,other,bytes)) {
            unsigned diff=0;
            for (unsigned k=0;k<bytes/4;k++) diff+=pixel[k]!=other[k];
            g3RecordFatal("fixed mismatch job=%llu index=%u live=%u variants=%u sceneBindings=%u",f->job,i,diff,changed,sceneBindings);
        }
        fprintf(stderr,"fixed sample=%llu index=%u arm=%c variants=%u ms=%.6f equal=921600\n",
                f->job,i,grey ? 'B' : 'A',variants,ms);
    }
    fixedCopy(live,YES,nil);
    fprintf(stderr,"fixed end=%llu sceneBindings=%u\n",f->job,binds);
    fixedFrame=nil;
}
#undef FIXED_REQUIRE

// SPDX-License-Identifier: GPL-2.0-or-later
// Mac fixed-replay diagnosis only. The game has already submitted the
// complete job. All probes run after rec_drain, without guest callbacks.
typedef struct {
    NSUInteger call,samplers;
    uint64_t vs,ps;
    uint32_t images,mips,bc;
} G3OriginDraw;

BOOL g3FixedTracingOrigin(void) { return fixedFrame && fixedFrame->originDraws; }

static char fixedOriginSamplerKey;
void g3FixedOriginSampler(id<MTLSamplerState> state,MTLSamplerDescriptor *descriptor) {
    objc_setAssociatedObject(state,&fixedOriginSamplerKey,descriptor,OBJC_ASSOCIATION_COPY_NONATOMIC);
}

void g3FixedOriginDraw(id<MTL4CommandBuffer> commands,uint64_t vs,uint64_t ps,uint32_t images,
                       uint32_t mips,uint32_t compressed,NSDictionary *samplers) {
    rec_cb_block(commands,^(id<MTL4CommandBuffer> cb) {
        FIXED_REQUIRE(cb && g_rx_enc && g3FixedTracingOrigin());
        G3OriginDraw d={fixedFrame->calls.length/sizeof(rec_t),fixedFrame->recordObjects.count,
                        vs,ps,images,mips,compressed};
        [fixedFrame->recordObjects addObject:samplers];
        [fixedFrame->originDraws appendBytes:&d length:sizeof(d)];
    });
}

static bool fixedOriginDrawOp(unsigned op) {
    return op==RO_R_DRAW || op==RO_R_DRAW_IDX || op==RO_R_DRAW_INST ||
           op==RO_R_DRAW_IND || op==RO_R_DRAW_IDX_IND;
}

@interface G3OriginImage : NSObject {
@public
    NSUInteger begin,end,slot,pass,draws,width,height;
    MTLPixelFormat format;
    BOOL scene;
    id<MTLBuffer> pixels;
}
@end
@implementation G3OriginImage
@end

typedef struct {
    NSUInteger call,slot;
    MTLResourceID original,limited;
} G3OriginProbe;

// Capture four-byte stored colors in command order. A full sweep observes
// the original passes. A prefix ends at one chosen render pass, with no
// downstream consumption of partial outputs. Retain its late store settings.
static NSArray<G3OriginImage *> *fixedOriginRun(id<MTLResidencySet> set,G3OriginImage *target,NSUInteger limit,
                                                const G3OriginProbe *probe) {
    G3FixedFrame *f=fixedFrame;
    const rec_t *calls=f->calls.bytes;
    NSUInteger count=f->calls.length/sizeof(rec_t);
    id<MTLDevice> dev=g_q4.device;
    id<MTL4CommandBuffer> buffers[128];
    __attribute__((objc_precise_lifetime)) id<MTL4CommandAllocator> alloc=[dev newCommandAllocator];
    FIXED_REQUIRE(alloc && f->buffers<=128 && !g_rx_enc && !g_rx_npend && f->lastSceneWrite);
    NSMutableArray<G3OriginImage *> *results=[NSMutableArray array];
    id previous=g_rx_cb;
    g_rx_cb=nil;
    NSUInteger n=0,begin=0,draws=0,pass=0;
    MTL4RenderPassDescriptor *pd=nil;
    MTLStoreAction store[8];
    id<MTL4ArgumentTable> fragment=nil;
    BOOL stopped=NO,applied=NO;
    for (NSUInteger i=0;i<count;i++) {
        rec_t call=calls[i];
        if (!g_rx_cb) {
            FIXED_REQUIRE(n<f->buffers);
            id<MTL4CommandBuffer> cb=[dev newCommandBuffer];
            FIXED_REQUIRE(cb);
            [cb beginCommandBufferWithAllocator:alloc];
            [cb useResidencySet:set];
            g_rx_cb=cb;
        }
        if (call.op==RO_COMMIT) {
            FIXED_REQUIRE(!g_rx_enc && !pd);
            [(id<MTL4CommandBuffer>)g_rx_cb endCommandBuffer];
            buffers[n++]=g_rx_cb;
            g_rx_cb=nil;
            continue;
        }
        if (call.op==RO_RE_BEGIN) {
            FIXED_REQUIRE(!pd && !g_rx_enc);
            pd=rec_id(call.a[0]);
            fragment=nil;
            begin=i;
            draws=0;
            ++pass;
            for (NSUInteger j=0;j<8;j++) store[j]=pd.colorAttachments[j].storeAction;
        } else if (call.op==RO_R_STORE_C) {
            FIXED_REQUIRE(pd && call.a[1]<8);
            store[call.a[1]]=call.a[0];
        }
        if (call.op==RO_R_TABLE && (call.a[1]&MTLRenderStageFragment)) fragment=rec_id(call.a[0]);
        if (fixedOriginDrawOp(call.op)) {
            FIXED_REQUIRE(pd && g_rx_enc);
            ++draws;
            if (target && target->begin==begin && draws>limit) continue;
        }
        if (probe && i==probe->call) {
            FIXED_REQUIRE(fragment && fixedOriginDrawOp(call.op) && target && target->begin==begin && draws==limit);
            [fragment setSamplerState:probe->limited atIndex:probe->slot];
            rec_exec(&call);
            [fragment setSamplerState:probe->original atIndex:probe->slot];
            applied=YES;
        } else rec_exec(&call);
        if (call.op==RO_RE_BEGIN || call.op==RO_CE_BEGIN) FIXED_REQUIRE(g_rx_enc);
        if (!pd || call.op!=RO_END) continue;
        FIXED_REQUIRE(!g_rx_enc);
        if (!target || target->begin==begin) {
            for (NSUInteger j=0;j<8;j++) {
                if (target && target->slot!=j) continue;
                MTLRenderPassColorAttachmentDescriptor *a=pd.colorAttachments[j];
                id<MTLTexture> t=a.texture;
                if (!t || store[j]==MTLStoreActionDontCare) continue;
                FIXED_REQUIRE(store[j]==MTLStoreActionStore);
                FIXED_REQUIRE(!a.slice && !a.level && t.sampleCount==1 && t.textureType==MTLTextureType2D &&
                    (t.pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB || t.pixelFormat==MTLPixelFormatBGRA8Unorm ||
                     t.pixelFormat==MTLPixelFormatR32Float || t.pixelFormat==MTLPixelFormatRG16Float));
                G3OriginImage *r=[G3OriginImage new];
                r->begin=begin; r->end=i; r->slot=j; r->pass=pass; r->draws=draws;
                r->width=t.width; r->height=t.height; r->format=t.pixelFormat;
                r->scene=(t.parentTexture ?: t)==(f->scene.parentTexture ?: f->scene);
                FIXED_REQUIRE(!r->scene || (t.width==1280 && t.height==720));
                NSUInteger pitch=t.width*4;
                r->pixels=[dev newBufferWithLength:pitch*t.height options:MTLResourceStorageModeShared];
                FIXED_REQUIRE(r->pixels);
                [results addObject:r];
                [set addAllocation:r->pixels];
                id<MTL4ComputeCommandEncoder> copy=[g_rx_cb computeCommandEncoder];
                FIXED_REQUIRE(copy);
                orderedCompute(copy);
                [copy copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                           sourceSize:MTLSizeMake(t.width,t.height,1) toBuffer:r->pixels destinationOffset:0
                   destinationBytesPerRow:pitch destinationBytesPerImage:r->pixels.length];
                [copy endEncoding];
            }
        }
        pd=nil;
        if (target ? target->begin==begin : f->lastSceneWrite==begin+1) {
            FIXED_REQUIRE(results.count && (!target || (results.count==1 && limit<=draws)));
            [(id<MTL4CommandBuffer>)g_rx_cb endCommandBuffer];
            buffers[n++]=g_rx_cb;
            g_rx_cb=nil;
            stopped=YES;
            break;
        }
    }
    FIXED_REQUIRE(applied==!!probe && stopped && !g_rx_cb && !g_rx_enc && n);
    g_rx_cb=previous;
    [set commit];
    fixedCopy(f->initial,YES,nil);
    for (dispatch_block_t restore in f->restoreArgs) restore();
    fixedSubmit(buffers,n);
    for (G3OriginImage *r in results) [set removeAllocation:r->pixels];
    [set commit];
    return results;
}

static unsigned fixedOriginDelta(G3OriginImage *a,G3OriginImage *b,uint8_t *mask) {
    FIXED_REQUIRE(a->begin==b->begin && a->end==b->end && a->slot==b->slot && a->width==b->width &&
                  a->height==b->height && a->format==b->format && a->draws==b->draws && a->scene==b->scene);
    if (!memcmp(a->pixels.contents,b->pixels.contents,a->pixels.length)) return 0;
    const uint32_t *x=a->pixels.contents,*y=b->pixels.contents;
    unsigned changed=0;
    for (NSUInteger i=0;i<a->width*a->height;i++) if (x[i]!=y[i]) {
        if (mask) mask[i]=1;
        ++changed;
    }
    return changed;
}

static unsigned fixedOriginVariation(id<MTLResidencySet> set,G3OriginImage *target,NSUInteger draws,unsigned repeats,uint8_t *mask) {
    G3OriginImage *first=nil;
    unsigned peak=0;
    for (unsigned i=0;i<repeats;i++) @autoreleasepool {
        G3OriginImage *now=fixedOriginRun(set,target,draws,NULL).firstObject;
        if (!i) first=now;
        else {
            unsigned changed=fixedOriginDelta(first,now,mask);
            if (changed>peak) peak=changed;
        }
    }
    return peak;
}

// The only altered draw is the final draw of a private prefix. Compare five
// unmodified and five LOD-limited prefixes, reversing their order each pair.
// No altered result reaches a consumer, a timing sample or an equality check.
static unsigned fixedOriginSamplerRuns(id<MTLResidencySet> set,G3OriginImage *target,NSUInteger hit,
                                       G3OriginDraw draw,const uint8_t *raw,const uint8_t *varying) {
    G3FixedFrame *f=fixedFrame;
    NSDictionary *samplers=f->recordObjects[draw.samplers];
    unsigned tested=0;
    for (NSNumber *slot in [samplers.allKeys sortedArrayUsingSelector:@selector(compare:)]) @autoreleasepool {
        id<MTLSamplerState> original=samplers[slot];
        MTLSamplerDescriptor *d=[objc_getAssociatedObject(original,&fixedOriginSamplerKey) copy];
        FIXED_REQUIRE(d && slot.unsignedIntegerValue<32);
        if (d.mipFilter==MTLSamplerMipFilterNotMipmapped || d.lodMaxClamp<=1 || d.lodMinClamp>1) continue;
        d.lodMaxClamp=1;
        __attribute__((objc_precise_lifetime)) id<MTLSamplerState> limited=[g_q4.device newSamplerStateWithDescriptor:d];
        FIXED_REQUIRE(limited && limited.gpuResourceID._impl!=original.gpuResourceID._impl);
        G3OriginProbe probe={draw.call,slot.unsignedIntegerValue,original.gpuResourceID,limited.gpuResourceID};
        G3OriginImage *first[2]={nil,nil};
        NSMutableData *masks[2]={[NSMutableData dataWithLength:1280*720],[NSMutableData dataWithLength:1280*720]};
        unsigned changed[2]={0},shared[2]={0};
        for (unsigned i=0;i<10;i++) @autoreleasepool {
            unsigned arm=(i^(i>>1))&1;
            G3OriginImage *image=fixedOriginRun(set,target,hit,arm ? &probe : NULL).firstObject;
            if (!first[arm]) first[arm]=image;
            else if (fixedOriginDelta(first[arm],image,masks[arm].mutableBytes)) ++changed[arm];
        }
        for (unsigned arm=0;arm<2;arm++) {
            const uint8_t *mask=masks[arm].bytes;
            for (unsigned i=0;i<1280*720;i++) shared[arm]+=mask[i] && raw[i] && varying[i];
        }
        unsigned split=fixedOriginDelta(first[0],first[1],NULL);
        fprintf(stderr,"fixed sampler=%llu slot=%lu original=%u limited=%u originalCommon=%u limitedCommon=%u split=%u\n",
                f->job,probe.slot,changed[0],changed[1],shared[0],shared[1],split);
        tested|=1u<<probe.slot;
    }
    return tested;
}

// A varying prefix need not stay varying after later overdraw. The search
// proposes a draw only. Always recheck its two adjacent prefixes separately.
static void fixedTraceOrigin(id<MTLResidencySet> set,const uint8_t *raw) {
    G3FixedFrame *f=fixedFrame;
    NSUInteger count=f->originDraws.length/sizeof(G3OriginDraw);
    const G3OriginDraw *records=f->originDraws.bytes;
    const rec_t *calls=f->calls.bytes;
    for (NSUInteger k=0;k<count;k++) {
        FIXED_REQUIRE(records[k].call<f->calls.length/sizeof(rec_t) && fixedOriginDrawOp(calls[records[k].call].op));
        FIXED_REQUIRE(!k || records[k].call>records[k-1].call);
    }
    G3OriginImage *target=nil;
    NSUInteger products=0,hit=0;
    unsigned delta=0,before=0,after=0,unique=0,common=0,tested=0;
    for (unsigned i=0;i<1280*720;i++) unique+=raw[i];
    G3OriginDraw selected={0};
    if (unique) @autoreleasepool {
        NSArray<G3OriginImage *> *baseline=fixedOriginRun(set,nil,0,NULL);
        products=baseline.count;
        for (unsigned j=1;j<5;j++) @autoreleasepool {
            NSArray<G3OriginImage *> *other=fixedOriginRun(set,nil,0,NULL);
            FIXED_REQUIRE(other.count==products);
            for (NSUInteger k=0;k<products;k++) {
                unsigned difference=fixedOriginDelta(baseline[k],other[k],NULL);
                if (!difference) continue;
                if (!target || baseline[k]->begin<target->begin ||
                    (baseline[k]->begin==target->begin && baseline[k]->slot<target->slot)) {
                    target=baseline[k];
                    delta=difference;
                }
                break;
            }
        }
        if (target && target->draws) {
            NSUInteger low=0,high=target->draws;
            while (high>low+1) {
                NSUInteger mid=(low+high)/2;
                if (fixedOriginVariation(set,target,mid,3,NULL)) high=mid;
                else low=mid;
            }
            before=fixedOriginVariation(set,target,low,5,NULL);
            // Only compare coordinates in the same storage. Equal sizes on
            // unrelated targets do not imply equal pixel locations.
            NSMutableData *mask=target->scene ? [NSMutableData dataWithLength:1280*720] : nil;
            after=fixedOriginVariation(set,target,high,5,mask.mutableBytes);
            if (mask) {
                const uint8_t *varying=mask.bytes;
                for (unsigned i=0;i<1280*720;i++) common+=varying[i] && raw[i];
            }
            hit=high;
            NSUInteger draw=0;
            for (NSUInteger i=target->begin+1;i<target->end;i++) {
                if (!fixedOriginDrawOp(calls[i].op) || ++draw!=hit) continue;
                for (NSUInteger k=0;k<count;k++) if (records[k].call==i) selected=records[k];
                break;
            }
            FIXED_REQUIRE(draw==hit);
            if (!before && common && selected.call)
                tested=fixedOriginSamplerRuns(set,target,hit,selected,raw,mask.bytes);
        }
    }
    fprintf(stderr,"fixed origin=%llu products=%lu pass=%lu slot=%lu width=%lu height=%lu format=%lu "
            "delta=%u draws=%lu hit=%lu before=%u after=%u vs=%016llx ps=%016llx images=%u mips=%u bc=%u "
            "scene=%u unique=%u common=%u tested=%u\n",
            f->job,products,target ? target->pass : 0,target ? target->slot : 0,
            target ? target->width : 0,target ? target->height : 0,target ? (NSUInteger)target->format : 0,
            delta,target ? target->draws : 0,hit,before,after,selected.vs,selected.ps,selected.images,selected.mips,selected.bc,
            target && target->scene,unique,common,tested);
}

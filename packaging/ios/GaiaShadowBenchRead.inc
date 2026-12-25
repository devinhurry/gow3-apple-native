// SPDX-License-Identifier: GPL-2.0-or-later
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
#include <simd/simd.h>
#include <os/lock.h>
#include "GaiaShadowSample.h"
#include "GaiaGroundLineage.h"
#include "GaiaD2Input.h"

// Existing serial render worker only; reset before every real fragment bind.
static G3GaiaD2Input g3GaiaBenchD2Input;
static BOOL g3GaiaBenchD2Capture,g3GaiaBenchD2Bound;
static unsigned g3GaiaBenchD2Attempts;
static BOOL g3GaiaBenchD2Reported;
static unsigned g3GaiaBenchD2AdapterWord;
static uint32_t g3GaiaBenchD2Aux[10];


static BOOL g3GaiaBenchEnabled(void) {
    const char *mode=getenv("G3_GAIA_SHADOW_SAMPLE_BENCH");
    return mode && !strcmp(mode,"exact-loaded-gaia-eight-ground-points");
}
#define G3_GAIA_BENCH_POINTS "600:635,614:636,620:626,598:631,719:594,756:617,743:608,800:630"
static const simd_uint2 g3GaiaBenchPoints[]={{600,635},{614,636},{620,626},{598,631},{719,594},{756,617},{743,608},{800,630}};
static BOOL g3GaiaBenchD2Describe(unsigned frame,unsigned order,id<MTLTexture> view) {
    const G3GaiaD2Input *s=&g3GaiaBenchD2Input;
    fprintf(stderr,"gaia-bench-d2-abi frame=%u order=%u scene=%08x logical_scene=%08x logical_slot3=%08x size=%u offset=%u "
        "scale=%a,%a origin=%a,%a width=%lu height=%lu r=%u a=%u\n",
        frame,order,s->scene,s->logicalScene,s->logicalSlot3,s->sizeInBytes,s->offsetWord&255u,
        g3_gaia_d2_constant(s,4),g3_gaia_d2_constant(s,5),g3_gaia_d2_constant(s,6),g3_gaia_d2_constant(s,7),
        (unsigned long)view.width,(unsigned long)view.height,(unsigned)view.swizzle.red,(unsigned)view.swizzle.alpha);
    fprintf(stderr,"gaia-bench-d2-aux frame=%u order=%u adapter_slot3=%u words29_to38=",frame,order,g3GaiaBenchD2AdapterWord);
    for(unsigned i=0;i<10;++i) fprintf(stderr,"%s%08x",i ? "," : "",g3GaiaBenchD2Aux[i]);
    fputc('\n',stderr);
    BOOL any=NO;
    for(unsigned i=0;i<sizeof g3GaiaBenchPoints/sizeof *g3GaiaBenchPoints;i++) {
        const simd_uint2 probe=g3GaiaBenchPoints[i];
        unsigned tx=0,ty=0;
        const bool known=g3_gaia_d2_texel(s,probe.x+0.5f,probe.y+0.5f,(unsigned)view.width,(unsigned)view.height,&tx,&ty);
        any|=known;
        fprintf(stderr,"gaia-bench-d2-coord frame=%u order=%u frag=%u,%u texel=%u,%u known=%u raster_coverage=unknown roi_verified=0\n",
                frame,order,probe.x,probe.y,tx,ty,known);
    }
    return any;
}

static BOOL g3GaiaBenchArm(id<MTLDevice> device) {
    if(!getenv("G3_GAIA_SHADOW_SAMPLE_BENCH") && !getenv("G3_GAIA_SHADOW_SAMPLE_LIBRARY") &&
       !getenv("G3_GAIA_SHADOW_SAMPLE_POINTS")) return YES;
    const char *lib=getenv("G3_GAIA_SHADOW_SAMPLE_LIBRARY");
    const char *points=getenv("G3_GAIA_SHADOW_SAMPLE_POINTS");
    if(g3GaiaBenchEnabled() && lib && lib[0]=='/' && points && !strcmp(points,G3_GAIA_BENCH_POINTS)) {
        id<MTLLibrary> library=[device newLibraryWithURL:[NSURL fileURLWithPath:@(lib)] error:nil];
        if([library newFunctionWithName:@"gaia_shadow_color_d2"] && [library newFunctionWithName:@"gaia_shadow_slot3_d2"] && [library newFunctionWithName:@"gaia_shadow_stencil"]) {
            fprintf(stderr,"gaia-shadow-bench armed=1 points=%s roi_verified=0\n",points);
            return YES;
        }
    }
    fprintf(stderr,"gaia-shadow-bench armed=0 reason=unqualified-mode-points-or-library\n");
    return NO;
}
// The real swizzled slot-4 view may have no other owner once its batch completes.
static id<MTLTexture> g3GaiaBenchSlot4;
static __weak id<MTLTexture> g3GaiaBenchDepth;
static G3ShadowStamp g3GaiaBenchSlot4Stamp;
static unsigned g3GaiaBenchSlot4Producer,g3GaiaBenchSlot4Frame,g3GaiaBenchDepthFrame,g3GaiaBenchClosedFrame;
static os_unfair_lock g3GaiaBenchSlotLock=OS_UNFAIR_LOCK_INIT;

// The headless bench host calls this at the actual output boundary, before it
// publishes the next frame number. Do not keep the temporary owner across frames.
void g3GaiaBenchOutputBoundary(unsigned finishedFrame) {
    if(!g3GaiaBenchEnabled()) return;
    os_unfair_lock_lock(&g3GaiaBenchSlotLock);
    if(finishedFrame>g3GaiaBenchClosedFrame) g3GaiaBenchClosedFrame=finishedFrame;
    if(g3GaiaBenchSlot4 && g3GaiaBenchSlot4Frame<=g3GaiaBenchClosedFrame) g3GaiaBenchSlot4=nil;
    os_unfair_lock_unlock(&g3GaiaBenchSlotLock);
}
static void g3GaiaBenchRememberSlot4(id<MTLTexture> view,unsigned frame,unsigned producer,G3ShadowStamp source) {
    os_unfair_lock_lock(&g3GaiaBenchSlotLock);
    if(g3_gaia_reader_frame_open(frame,g3GaiaBenchClosedFrame)) {
        g3GaiaBenchSlot4=view; g3GaiaBenchSlot4Producer=producer; g3GaiaBenchSlot4Frame=frame;
        g3GaiaBenchSlot4Stamp=source;
    }
    os_unfair_lock_unlock(&g3GaiaBenchSlotLock);
}
static BOOL g3GaiaBenchFrameOpen(unsigned frame) {
    os_unfair_lock_lock(&g3GaiaBenchSlotLock);
    const BOOL open=g3_gaia_reader_frame_open(frame,g3GaiaBenchClosedFrame);
    os_unfair_lock_unlock(&g3GaiaBenchSlotLock);
    return open;
}
static void g3GaiaBenchForgetSlot4(unsigned frame) {
    os_unfair_lock_lock(&g3GaiaBenchSlotLock);
    if(g3GaiaBenchSlot4Frame==frame) g3GaiaBenchSlot4=nil;
    os_unfair_lock_unlock(&g3GaiaBenchSlotLock);
}
typedef enum { G3GaiaViewMissing,G3GaiaViewChanged,G3GaiaViewPinned } G3GaiaPinState;
static id<MTLTexture> g3GaiaBenchPinSlot4(unsigned frame,unsigned producer,G3ShadowStamp source,G3GaiaPinState *state) {
    id<MTLTexture> view=nil;
    os_unfair_lock_lock(&g3GaiaBenchSlotLock);
    if(!g3GaiaBenchSlot4 || !g3_gaia_reader_frame_open(frame,g3GaiaBenchClosedFrame)) *state=G3GaiaViewMissing;
    else if(g3GaiaBenchSlot4Frame!=frame || g3GaiaBenchSlot4Producer!=producer ||
            !g3_shadow_stamp_equal(g3GaiaBenchSlot4Stamp,source)) *state=G3GaiaViewChanged;
    else { view=g3GaiaBenchSlot4; *state=G3GaiaViewPinned; }
    os_unfair_lock_unlock(&g3GaiaBenchSlotLock);
    return view;
}
static G3GaiaTransfer g3GaiaBenchProducerTransfer,g3GaiaBenchResolveIn,g3GaiaBenchResolveOut;
static BOOL g3GaiaBenchResolveIdentity;
static G3GaiaTransfer g3GaiaBenchTransfer(MTLPixelFormat format) {
    if(format==MTLPixelFormatBGRA8Unorm) return G3GaiaTransferUNorm;
    if(format==MTLPixelFormatBGRA8Unorm_sRGB) return G3GaiaTransferSRGB;
    return G3GaiaTransferUnknown;
}
static G3GaiaTransferPair g3GaiaBenchSlotTransfers(id<MTLTexture> direct,id<MTLTexture> resolved) {
    const MTLTextureSwizzle r=direct.swizzle.red,s=resolved.swizzle.red;
    return (G3GaiaTransferPair){
        .writer=g3GaiaBenchProducerTransfer,.direct=g3GaiaBenchTransfer(direct.pixelFormat),
        .resolveInput=g3GaiaBenchResolveIn,.resolveOutput=g3GaiaBenchResolveOut,
        .resolved=g3GaiaBenchTransfer(resolved.pixelFormat),
        .sameShaderR=(r==s) && (r==MTLTextureSwizzleRed || r==MTLTextureSwizzleBlue),
        .identityResolveChannels=g3GaiaBenchResolveIdentity};
}

static unsigned g3GaiaBenchFront,g3GaiaBenchBack,g3GaiaBenchControl;
static BOOL g3GaiaBenchStencilChanged,g3GaiaBenchDone,g3GaiaBenchProduced;

static os_unfair_lock g3GaiaGroundLock=OS_UNFAIR_LOCK_INIT;
static G3GaiaGroundDraw g3GaiaGroundDraw;
#if G3_TRACK_GUEST_EOP
// The GNM encoder alone writes/reads these gates; scanout reads only the guarded receipt.
static unsigned g3GaiaGroundMarkFrame,g3GaiaGroundMarkOrder;
#endif
static void g3GaiaBenchNoteGroundConsumer(unsigned frame,unsigned order,unsigned producer,unsigned resolve,
                                          uint64_t vs,uint64_t ps,unsigned slot,unsigned mask,id<MTLTexture> target,BOOL direct) {
    os_unfair_lock_lock(&g3GaiaGroundLock);
    g3GaiaGroundDraw=(G3GaiaGroundDraw){.frame=frame,.drawOrder=order,.producer=producer,.resolve=resolve,.directVideo=direct};
#if G3_TRACK_GUEST_EOP
    g3GaiaGroundMarkFrame=direct ? frame : 0; g3GaiaGroundMarkOrder=direct ? order : 0;
#endif
    os_unfair_lock_unlock(&g3GaiaGroundLock);
    fprintf(stderr,"gaia-bench-consumer-target frame=%u order=%u producer=%u resolve=%u vs=%016llx ps=%016llx "
            "slot=%u direct_video=%u mask=%x width=%lu height=%lu format=%lu roi_verified=0\n",
            frame,order,producer,resolve,(unsigned long long)vs,(unsigned long long)ps,slot,direct,mask,
            (unsigned long)target.width,(unsigned long)target.height,(unsigned long)target.pixelFormat);
}
#if G3_TRACK_GUEST_EOP
static void g3GaiaBenchNoteGroundWriter(unsigned frame,unsigned order,G3ObservedWriter writer) {
    g3GaiaGroundMarkFrame=g3GaiaGroundMarkOrder=0;
    os_unfair_lock_lock(&g3GaiaGroundLock);
    if(g3GaiaGroundDraw.frame==frame && g3GaiaGroundDraw.drawOrder==order && g3GaiaGroundDraw.directVideo)
        g3GaiaGroundDraw.consumerTarget=writer;
    os_unfair_lock_unlock(&g3GaiaGroundLock);
}
#endif
static void g3GaiaBenchGroundChanged(void) {
    os_unfair_lock_lock(&g3GaiaGroundLock);
    if(g3GaiaGroundDraw.frame) g3GaiaGroundDraw.changedBeforeOutput=true;
    os_unfair_lock_unlock(&g3GaiaGroundLock);
}
// scanout calls the host observer synchronously on this exact thread after
// the copy completes; do not match this receipt to another callback by number.
static _Thread_local G3GaiaGroundDraw g3GaiaGroundOutputDraw;
static _Thread_local G3GaiaGroundOutput g3GaiaGroundOutputWriter;
static void g3GaiaBenchGroundScanout(G3GaiaGroundOutput output) {
    if(!g3GaiaBenchEnabled()) return;
    os_unfair_lock_lock(&g3GaiaGroundLock);
    g3GaiaGroundOutputDraw=g3GaiaGroundDraw;
    g3GaiaGroundDraw=(G3GaiaGroundDraw){0};
    os_unfair_lock_unlock(&g3GaiaGroundLock);
    g3GaiaGroundOutputWriter=output;
}
void g3GaiaBenchGroundOutputObserved(unsigned absoluteOutput) {
    const G3GaiaGroundDraw d=g3GaiaGroundOutputDraw;
    const G3GaiaGroundOutput output=g3GaiaGroundOutputWriter;
    g3GaiaGroundOutputDraw=(G3GaiaGroundDraw){0};
    g3GaiaGroundOutputWriter=(G3GaiaGroundOutput){0};
    if(d.frame) fprintf(stderr,"gaia-bench-ground-lineage sample_frame=%u sample_order=%u output_frame=%u status=%u actual_snapshot=%u "
                        "slot=%u job=%llu storage=%llu write=%llu snapshot=%llu roi_verified=0\n",
        d.frame,d.drawOrder,absoluteOutput,(unsigned)g3_gaia_ground_join(d,output),output.actualSnapshot,output.displayed.slot,
        (unsigned long long)output.displayed.job,(unsigned long long)output.displayed.storage,
        (unsigned long long)output.displayed.write,(unsigned long long)output.displayed.snapshot);
}
static BOOL g3GaiaBenchReject(const char *stage,NSError *failure) {
    fprintf(stderr,"gaia-shadow-point status=unknown stage=%s domain=%s code=%ld\n",
            stage,failure ? (failure.domain.UTF8String ?: "-") : "-",(long)failure.code);
    return NO;
}

- (BOOL)gaiaBenchRead:(id<MTLTexture>)ms resolved:(id<MTLTexture>)resolved stencilOwner:(id<MTLTexture>)depth
               frame:(unsigned)frame producer:(unsigned)producer resolveEvent:(unsigned)resolveEvent
                stamp:(G3ShadowStamp)stamp d2Input:(const G3GaiaD2Input *)d2 {
    if(!resolved || resolved.width!=1280 || resolved.height!=720 || resolved.textureType!=MTLTextureType2D ||
       resolved.sampleCount!=1 || !producer || !resolveEvent || !stamp.mapping ||
       (ms && (ms.width!=1280 || ms.height!=720 || ms.textureType!=MTLTextureType2DMultisample || ms.sampleCount!=2)) ||
       (!ms && !d2))
        return g3GaiaBenchReject("reader-shape-or-ids",nil);
    const G3GaiaTransferPair transfers=g3GaiaBenchSlotTransfers(ms,resolved);
    if(ms && !g3_gaia_accounted_slots(transfers)) return g3GaiaBenchReject("reader-transfer",nil);
    if(!g3GaiaBenchFrameOpen(frame)) return g3GaiaBenchReject("frame-closed-before-command",nil);
    const char *lib=getenv("G3_GAIA_SHADOW_SAMPLE_LIBRARY");
    if(!lib || lib[0]!='/') return g3GaiaBenchReject("library-path",nil);
    NSError *failure=nil;
    id<MTLLibrary> library=[_device newLibraryWithURL:[NSURL fileURLWithPath:@(lib)] error:&failure];
    if(!library) return g3GaiaBenchReject("library-open",failure);
    id<MTLFunction> sample=[library newFunctionWithName:(ms ? @"gaia_shadow_color_d2" : @"gaia_shadow_slot3_d2")];
    if(!sample) return g3GaiaBenchReject("library-color-entry",nil);
    id<MTLComputePipelineState> colorPipe=[_device newComputePipelineStateWithFunction:sample error:&failure];
    if(!colorPipe) return g3GaiaBenchReject("color-pipeline",failure);
    const BOOL allowStencil=ms && depth && !g3GaiaBenchStencilChanged &&
        g3GaiaBenchDepthFrame==frame && depth.textureType==MTLTextureType2DMultisample &&
        depth.sampleCount==2 && depth.width==1280 && depth.height==720 &&
        depth.pixelFormat==MTLPixelFormatDepth32Float_Stencil8;
    id<MTLTexture> stencil=allowStencil ? [depth newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8] : nil;
    id<MTLFunction> stencilFunction=stencil ? [library newFunctionWithName:@"gaia_shadow_stencil"] : nil;
    id<MTLComputePipelineState> stencilPipe=stencilFunction ?
        [_device newComputePipelineStateWithFunction:stencilFunction error:nil] : nil;
    // Candidate placement from the authentic Gaia preview 8510;
    // these are not certified feet coordinates until the same output is reviewed.
    const simd_uint2 *xy=g3GaiaBenchPoints;
    const uint32_t count=sizeof g3GaiaBenchPoints/sizeof *xy;
    simd_uint4 probe[sizeof g3GaiaBenchPoints/sizeof *xy];
    BOOL hasCoordinate=NO;
    for(unsigned i=0;i<count;++i) {
        unsigned x,y;
        const BOOL known=g3_gaia_d2_texel(d2,xy[i].x+0.5f,xy[i].y+0.5f,(unsigned)resolved.width,(unsigned)resolved.height,&x,&y);
        hasCoordinate|=known;
        probe[i]=(simd_uint4){xy[i].x,xy[i].y,known ? x : UINT_MAX,known ? y : UINT_MAX};
    }
    if(!ms && !hasCoordinate) return g3GaiaBenchReject("slot3-coordinates-unavailable",nil);
    id<MTLBuffer> points=[_device newBufferWithBytes:probe length:sizeof(probe) options:MTLResourceStorageModeShared];
    id<MTLBuffer> size=[_device newBufferWithBytes:&count length:sizeof(count) options:MTLResourceStorageModeShared];
    id<MTLBuffer> values=[_device newBufferWithLength:2*sizeof(simd_float4)*count options:MTLResourceStorageModeShared];
    id<MTLBuffer> stencilValues=stencilPipe ?
        [_device newBufferWithLength:sizeof(simd_uint4)*count options:MTLResourceStorageModeShared] : nil;
    id<MTL4CommandBuffer> cmd=[_device newCommandBuffer];
    id<MTL4CommandAllocator> allocator=[_device newCommandAllocator];
    id<MTLResidencySet> set=[_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&failure];
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=3;
    layout.maxTextureBindCount=2;
    if(!points || !size || !values) return g3GaiaBenchReject("sample-buffers",nil);
    if(!cmd || !allocator) return g3GaiaBenchReject("sample-command",nil);
    if(!set) return g3GaiaBenchReject("sample-residency",failure);
    id<MTL4ArgumentTable> t=[_device newArgumentTableWithDescriptor:layout error:&failure];
    id<MTL4ArgumentTable> st=stencilValues ? [_device newArgumentTableWithDescriptor:layout error:nil] : nil;
    if(!t) return g3GaiaBenchReject("sample-arguments",failure);
    id<MTLTexture> msRoot=g3TextureRoot(ms),resolvedRoot=g3TextureRoot(resolved);
    if(!resolvedRoot || (ms && (!msRoot || msRoot==resolvedRoot))) return g3GaiaBenchReject("sample-physical-residency",nil);
    NSMutableArray *retained=[NSMutableArray arrayWithArray:@[resolved,resolvedRoot,points,size,values,cmd,allocator,set,t,colorPipe]];
    for(id<MTLAllocation> a in @[resolvedRoot,points,size,values]) [set addAllocation:a];
    if(ms) { [retained addObjectsFromArray:@[ms,msRoot]]; [set addAllocation:msRoot]; }
    const BOOL readStencil=st && stencil && stencilPipe && stencilValues;
    const G3GaiaStencilFace front=g3_gaia_stencil_face(g3GaiaBenchControl,g3GaiaBenchFront,g3GaiaBenchBack,false);
    const G3GaiaStencilFace back=g3_gaia_stencil_face(g3GaiaBenchControl,g3GaiaBenchFront,g3GaiaBenchBack,true);
    fprintf(stderr,"gaia-bench-stencil frame=%u depth_frame=%u enabled=%u front_compare=%u front_ref=%u front_read=%u "
            "front_write=%u back_compare=%u back_ref=%u back_read=%u back_write=%u possible_depth_root_write=%u "
            "typed_plane=%u stencil_bound=%u coverage=unknown\n",frame,g3GaiaBenchDepthFrame,front.enabled,
            front.compare,front.reference,front.readMask,front.writeMask,back.compare,back.reference,back.readMask,
            back.writeMask,g3GaiaBenchStencilChanged,stencil!=nil,readStencil);
    if(readStencil) {
        [set addAllocation:depth]; [set addAllocation:stencilValues];
        [retained addObjectsFromArray:@[depth,stencil,stencilValues,st,stencilPipe]];
    }
    [set commit];
    [cmd beginCommandBufferWithAllocator:allocator];
    [cmd useResidencySet:set];
    id<MTL4ComputeCommandEncoder> e=[cmd computeCommandEncoder];
    if(!e) { [cmd endCommandBuffer]; return g3GaiaBenchReject("sample-encoder",nil); }
    orderedCompute(e);
    [t setAddress:points.gpuAddress atIndex:0];
    [t setAddress:values.gpuAddress atIndex:1];
    [t setAddress:size.gpuAddress atIndex:2];
    if(ms) [t setTexture:ms.gpuResourceID atIndex:0];
    [t setTexture:resolved.gpuResourceID atIndex:1];
    [e setComputePipelineState:colorPipe]; [e setArgumentTable:t];
    [e dispatchThreads:MTLSizeMake(count,1,1) threadsPerThreadgroup:MTLSizeMake(count,1,1)];
    if(readStencil) {
        [st setAddress:points.gpuAddress atIndex:0];
        [st setAddress:stencilValues.gpuAddress atIndex:1];
        [st setAddress:size.gpuAddress atIndex:2];
        [st setTexture:stencil.gpuResourceID atIndex:0];
        [e setComputePipelineState:stencilPipe]; [e setArgumentTable:st];
        [e dispatchThreads:MTLSizeMake(count,1,1) threadsPerThreadgroup:MTLSizeMake(count,1,1)];
    }
    [e endEncoding]; [cmd endCommandBuffer];
    if(![self submit:cmd retaining:retained error:&failure])
        return g3GaiaBenchReject("sample-gpu-feedback",failure);
    if(!g3GaiaBenchFrameOpen(frame)) return g3GaiaBenchReject("frame-closed-after-command",nil);
    fprintf(stderr,"gaia-shadow-point stage=sample-gpu-complete frame=%u producer=%u resolve=%u stencil_bound=%u\n",
            frame,producer,resolveEvent,readStencil);
    const simd_float4 *p=values.contents;
    const simd_uint4 *z=readStencil ? stencilValues.contents : NULL;
    unsigned complete=0;
    for(unsigned i=0;i<count;++i) {
        const simd_float4 ra=p[i*2+1];
        if(d2) fprintf(stderr,"gaia-bench-d2-ra frame=%u producer=%u resolve=%u frag=%u,%u mapped=%u,%u r=%.6f a=%.6f known=%u coverage=unknown\n",
            frame,producer,resolveEvent,xy[i].x,xy[i].y,probe[i].z,probe[i].w,ra.x,ra.y,ra.w==1);
        if(!ms) { complete+=ra.w==1; continue; }
        if(p[i*2].w==1) {
            ++complete;
            fprintf(stderr,"gaia-shadow-point frame=%u x=%u y=%u map=%llu producer=%u resolve=%u "
                "ms0=%.6f ms1=%.6f single=%.6f stencil_known=%u stencil0=%u stencil1=%u "
                "front=%x back=%x control=%x stencil_phase=post-consumer writer_transfer=%u resolve_in=%u resolve_out=%u reader_transfer=%u shader_r_swizzle=%u linear_average_expected=%u roi_verified=0\n",
                frame,xy[i].x,xy[i].y,(unsigned long long)stamp.mapping,producer,resolveEvent,
                p[i*2].x,p[i*2].y,p[i*2].z,z && z[i].w==1,z ? z[i].x : 0,z ? z[i].y : 0,
                g3GaiaBenchFront,g3GaiaBenchBack,g3GaiaBenchControl,
                (unsigned)g3GaiaBenchProducerTransfer,(unsigned)g3GaiaBenchResolveIn,
                (unsigned)g3GaiaBenchResolveOut,(unsigned)transfers.direct,(unsigned)ms.swizzle.red,
                g3_gaia_linear_slots(transfers));
        }
    }
    if(!ms) return complete!=0;
    if(complete!=count) fprintf(stderr,"gaia-shadow-point status=unknown reason=incomplete count=%u expected=%u\n",complete,count);
    return complete==count;
}
#endif

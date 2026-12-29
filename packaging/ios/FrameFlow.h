// SPDX-License-Identifier: MIT
// Metal 4 port of nxnative nvn_fg_flow.inc. See third_party/nxnative/README.md.
#pragma once
#import "QueueOrder.h"
#import "RenderGraphFlow.h"
#import <mach-o/getsect.h>
#import <mach-o/ldsyms.h>

// v1.5.4 fgwarp shader and dispatch parameters from upstream
// 100a5f2fe9e5ec6425ac80c54e3ea555ca089baf (MIT; see fgwarp.LICENSE).
// Own the history here; capture, GPU completion, and presentation are shared.
typedef struct { int32_t radius, coarse, patch, sub; float lambda, zbias; int32_t gx, gy; } FgwParams;
enum { FW_LUMA, FW_DOWN, FW_SEARCH, FW_MED, FW_CONF, FW_PIN, FW_PICK, FW_WARP };
@interface FgFlow : NSObject { @public
    id<MTLComputePipelineState> pipe[8];
    id<MTLTexture> history[3], pyramid[3][5], mv[5], filtered, confidence, pinned, picked;
    id<MTLBuffer> parameters[3];
    NSUInteger widths[5], heights[5];
    uint64_t seq[3];
    G3FlowLayout layout;
    G3FlowPlan lastPlan;
    unsigned lastEncoders;
    id<MTLResidencySet> resident;
    id<MTL4ArgumentTable> args; // Metal snapshots bindings at dispatch.
}
@end
@implementation FgFlow
@end
static id<MTLTexture> fg_flow_tex(id<MTLDevice> device, MTLPixelFormat format, NSUInteger w, NSUInteger h) {
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
    desc.storageMode = MTLStorageModePrivate;
    desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    return [device newTextureWithDescriptor:desc];
}
static id<MTLLibrary> g3FlowLibrary(id<MTLDevice> device, NSError **error) {
    unsigned long length=0;
    const void *bytes=getsectiondata(&_mh_execute_header,"__TEXT","__g3flow",&length);
    if (!bytes || !length) return nil;
    dispatch_data_t data=dispatch_data_create(bytes,length,nil,^{});
    return [device newLibraryWithData:data error:error];
}

static FgFlow *fg_flow_create(id<MTLDevice> device, id<MTL4Compiler> compiler, id<MTLLibrary> lib,
                           NSUInteger w, NSUInteger h, BOOL vectorsOnly, G3RGMode mode, NSError **error) {
    MTLPixelFormat format=MTLPixelFormatBGRA8Unorm;
    if (!w || !h || w>16384 || h>16384 || (unsigned)mode>G3RGStrict) return nil;
    FgFlow *flow = [FgFlow new];
    if (!flow) return nil;
    G3FlowLayout layout=flow->layout=g3FlowLayout(mode,w,h,vectorsOnly);
    flow->resident=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
    if (!flow->resident) return nil;
    MTL4ArgumentTableDescriptor *bindings=[MTL4ArgumentTableDescriptor new];
    bindings.maxTextureBindCount=5;
    bindings.maxBufferBindCount=1;
    flow->args=[device newArgumentTableWithDescriptor:bindings error:error];
    if (!flow->args) return nil;
    NSArray *names = @[@"fgw_luma0", @"fgw_down2", @"fgw_search", @"fgw_median", @"fgw_conf", @"fgw_pin", @"fgw_pick", @"fgw_interp"];
    for (int i = 0; i < (vectorsOnly ? FW_PICK : 8); ++i) {
        MTL4LibraryFunctionDescriptor *fn=[MTL4LibraryFunctionDescriptor new];
        fn.library=lib;
        fn.name=names[i];
        MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];
        desc.computeFunctionDescriptor=fn;
        flow->pipe[i]=[compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:nil error:error];
        if (!flow->pipe[i]) return nil;
    }
    NSUInteger lw = (w + 3)/4, lh = (h + 3)/4;
    for (unsigned l=0;l<layout.levels;++l) {
        flow->widths[l] = lw; flow->heights[l] = lh;
        flow->mv[l] = fg_flow_tex(device, MTLPixelFormatRG16Float, lw, lh);
        if (!flow->mv[l]) return nil;
        for (unsigned k=0;k<layout.slots;++k) {
            flow->pyramid[k][l] = fg_flow_tex(device, MTLPixelFormatR16Float, lw, lh);
            if (!flow->pyramid[k][l]) return nil;
        }
        lw = (lw + 1)/2; lh = (lh + 1)/2;
    }
    for (unsigned k=0;k<layout.slots;++k) {
        if (!vectorsOnly) flow->history[k] = fg_flow_tex(device, format, w, h);
        flow->parameters[k] = [device newBufferWithLength:256 * 8 options:MTLResourceStorageModeShared];
        if ((!vectorsOnly && !flow->history[k]) || !flow->parameters[k]) return nil;
        *(FgwParams *)((char *)flow->parameters[k].contents + 7 * 256) =
            (FgwParams){0, 0, 0, 30, .6f, 1.2f, 0, 0};
        for (unsigned l=0;l<=layout.top;++l) {
            FgwParams *p = (void *)((char *)flow->parameters[k].contents + l * 256);
            *p = (FgwParams){l == layout.top ? (int)MIN(4, MAX(flow->widths[l]/4, 2)) : 1, l != layout.top, 1, l == 0, .02f, .005f, 0, 0};
        }
    }
    lw = flow->widths[0]; lh = flow->heights[0];
    flow->filtered = fg_flow_tex(device, MTLPixelFormatRG16Float, lw, lh);
    flow->confidence = fg_flow_tex(device, MTLPixelFormatR16Float, lw, lh);
    flow->pinned = fg_flow_tex(device, MTLPixelFormatRG16Float, lw, lh);
    if (!vectorsOnly) flow->picked = fg_flow_tex(device, MTLPixelFormatRGBA32Float, (w + 1)/2, (h + 1)/2);
    if (!flow->filtered || !flow->confidence || !flow->pinned || (!vectorsOnly && !flow->picked)) return nil;
    for (unsigned l=0;l<layout.levels;l++) {
        [flow->resident addAllocation:flow->mv[l]];
        for (unsigned k=0;k<layout.slots;k++) [flow->resident addAllocation:flow->pyramid[k][l]];
    }
    for (unsigned k=0;k<layout.slots;k++) {
        if (!vectorsOnly) [flow->resident addAllocation:flow->history[k]];
        [flow->resident addAllocation:flow->parameters[k]];
    }
    [flow->resident addAllocation:flow->filtered];
    [flow->resident addAllocation:flow->confidence];
    [flow->resident addAllocation:flow->pinned];
    if (!vectorsOnly) [flow->resident addAllocation:flow->picked];
    [flow->resident commit];
    return flow;
}
static inline FgFlow *fg_flow_new(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,
                                  NSUInteger w,NSUInteger h,G3RGMode mode,NSError **error) {
    return fg_flow_create(device,compiler,lib,w,h,NO,mode,error);
}

// Use the same shader bindings for split and grouped execution. Between
// commands in one encoder, a queue barrier cannot order earlier work in
// that encoder. Express the actual producer and consumer stages here.
typedef struct {
    __unsafe_unretained id<MTL4CommandBuffer> cb;
    id<MTL4ComputeCommandEncoder> encoder;
    MTLStages stage;
    unsigned encoders,dispatches,copies;
    BOOL native;
} G3FlowPass;

static id<MTL4ComputeCommandEncoder> fg_flow_step(G3FlowPass *pass,MTLStages stage) {
    if (!pass->native || !pass->encoder) {
        [pass->encoder endEncoding];
        pass->encoder=[pass->cb computeCommandEncoder];
        if (!pass->encoder) return nil;
        orderedCompute(pass->encoder);
        ++pass->encoders;
    } else {
        [pass->encoder barrierAfterEncoderStages:pass->stage beforeEncoderStages:stage
                              visibilityOptions:MTL4VisibilityOptionDevice];
    }
    pass->stage=stage;
    if (stage==MTLStageBlit) ++pass->copies;
    else ++pass->dispatches;
    return pass->encoder;
}

static BOOL fg_flow_dispatch(G3FlowPass *pass,FgFlow *f,int step,
                             id<MTLTexture> a,id<MTLTexture> b,id<MTLTexture> c,
                             id<MTLTexture> d,id<MTLTexture> e,int slot,int param,
                             NSUInteger w,NSUInteger h) {
    id<MTL4ComputeCommandEncoder> cmd=fg_flow_step(pass,MTLStageDispatch);
    if (!cmd) return NO;
    [cmd setComputePipelineState:f->pipe[step]];
    [f->args setTexture:a.gpuResourceID atIndex:0];
    [f->args setTexture:b.gpuResourceID atIndex:1];
    if (c) [f->args setTexture:c.gpuResourceID atIndex:2];
    if (d) [f->args setTexture:d.gpuResourceID atIndex:3];
    if (e) [f->args setTexture:e.gpuResourceID atIndex:4];
    if (param >= 0) [f->args setAddress:f->parameters[slot].gpuAddress+param*256 atIndex:0];
    [cmd setArgumentTable:f->args];
    [cmd dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(16, 8, 1)];
    return YES;
}

static BOOL fg_flow_match(G3FlowPass *pass,FgFlow *f,G3FlowPlan plan,
                          id<MTLTexture> input,id<MTLTexture> output) {
    unsigned k=plan.current,p=plan.previous;
    if (!fg_flow_dispatch(pass,f,FW_LUMA,input,f->pyramid[k][0],nil,nil,nil,k,-1,f->widths[0],f->heights[0])) return NO;
    for (unsigned l=1;l<f->layout.levels;++l)
        if (!fg_flow_dispatch(pass,f,FW_DOWN,f->pyramid[k][l-1],f->pyramid[k][l],nil,nil,nil,k,-1,
                              f->widths[l],f->heights[l])) return NO;
    if (!plan.match) return YES;
    // Coarsest search ignores the predictor, but needs a distinct binding.
    for (int l=(int)f->layout.top;l>=0;--l)
        if (!fg_flow_dispatch(pass,f,FW_SEARCH,f->pyramid[k][l],f->pyramid[p][l],
                              l==(int)f->layout.top ? f->filtered : f->mv[l+1],f->mv[l],nil,
                              k,l,f->widths[l],f->heights[l])) return NO;
    NSUInteger lw=f->widths[0],lh=f->heights[0];
    if (!fg_flow_dispatch(pass,f,FW_MED,f->mv[0],f->filtered,nil,nil,nil,k,-1,lw,lh)) return NO;
    // The GPU clears the writable global-motion counters. CPU writes here
    // would race the previous use of this slot on an in-flight submission.
    id<MTL4ComputeCommandEncoder> clear=fg_flow_step(pass,MTLStageBlit);
    if (!clear) return NO;
    [clear copyFromBuffer:f->parameters[k] sourceOffset:7*256 toBuffer:f->parameters[k]
         destinationOffset:6*256 size:sizeof(FgwParams)];
    if (!fg_flow_dispatch(pass,f,FW_CONF,f->pyramid[k][0],f->pyramid[p][0],f->filtered,f->confidence,nil,k,6,lw,lh)) return NO;
    if (!fg_flow_dispatch(pass,f,FW_PIN,f->filtered,f->confidence,f->pinned,nil,nil,k,-1,lw,lh)) return NO;
    if (f->layout.vectorsOnly) return YES;
    id<MTLTexture> current=pass->native ? input : f->history[k];
    if (!fg_flow_dispatch(pass,f,FW_PICK,f->history[p],current,f->pinned,f->picked,nil,
                          k,6,f->picked.width,f->picked.height)) return NO;
    return fg_flow_dispatch(pass,f,FW_WARP,f->history[p],current,f->picked,output,f->history[plan.older],
                            k,-1,output.width,output.height);
}

static BOOL fg_flow_image(id<MTLTexture> image,FgFlow *f) {
    return !image.parentTexture && !image.buffer && image.device==f->resident.device && image.textureType==MTLTextureType2D &&
           image.pixelFormat==MTLPixelFormatBGRA8Unorm && image.sampleCount==1 &&
           image.width==f->layout.width && image.height==f->layout.height;
}

static BOOL fg_flow_finish(G3FlowPass *pass,FgFlow *f,G3FlowPlan plan,BOOL ok) {
    [pass->encoder endEncoding];
    if (!ok || pass->copies!=plan.copies || pass->dispatches!=plan.dispatches ||
        pass->encoders!=(pass->native ? 1 : plan.copies+plan.dispatches)) return NO;
    f->lastPlan=plan;
    f->lastEncoders=pass->encoders;
    return YES;
}

static void fg_flow_advance(FgFlow *f,uint64_t seq,BOOL reset) {
    if (reset) memset(f->seq,0,sizeof(f->seq));
    f->seq[f->lastPlan.current]=seq;
}

static inline int fg_flow_encode(id<MTL4CommandBuffer> cb,FgFlow *f,id<MTLTexture> input,id<MTLTexture> output,
                          uint64_t seq,uint64_t previous,int reset) {
    if (!cb || !f || f->layout.vectorsOnly || !seq || !fg_flow_image(input,f) ||
        (output && (!fg_flow_image(output,f) || output==input))) return -1;
    for (unsigned i=0;i<f->layout.slots;i++)
        if (input==f->history[i] || output==f->history[i]) return -1;
    G3FlowPlan plan=g3FlowPlan(f->layout,f->seq,seq,previous,reset,output!=nil);
    [cb useResidencySet:f->resident];
    G3FlowPass pass={.cb=cb,.native=f->layout.native};
    id<MTLTexture> history=f->history[plan.current];
    if (history && !pass.native) {
        id<MTL4ComputeCommandEncoder> copy=fg_flow_step(&pass,MTLStageBlit);
        if (!copy) return -1;
        [copy copyFromTexture:input toTexture:history];
    }
    BOOL ok=fg_flow_match(&pass,f,plan,input,output);
    if (ok && history && pass.native) {
        // Only now can frame N replace frame N-2. The dispatch-to-blit
        // barrier protects both the final warp read and the live input.
        id<MTL4ComputeCommandEncoder> copy=fg_flow_step(&pass,MTLStageBlit);
        if (copy) [copy copyFromTexture:input toTexture:history];
        else ok=NO;
    }
    if (!fg_flow_finish(&pass,f,plan,ok)) return -1;
    // Interpolation submissions are enqueued consecutively by a single
    // producer. A rejected commit stops the session before another capture.
    fg_flow_advance(f,seq,reset);
    return plan.match;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "Upscale.h"
#import "FrameFlow.h"
#include "SceneSize.h"

// Immutable metadata for one registered scene writer. A nil color denotes
// the registered texture itself (avoid a reference cycle with its metadata).
@interface G3TemporalSource : NSObject {
@public
    id<MTLTexture> color, depth;
    id<MTL4FXTemporalScaler> prepared;
    // Reuse only for the same pair of allocations. Never extend the
    // lifetime of a discarded full scene depth attachment.
    __weak id<MTLTexture> depthSource;
    id<MTL4ArgumentTable> depthArgs;
    uint64_t frame, projection;
    float jitterX,jitterY;
    BOOL reversed;
}
@end
@implementation G3TemporalSource
@end

static inline float g3Halton(uint64_t index,unsigned base) {
    float value=0,weight=1;
    for (;index;index/=base) { weight/=base; value+=weight*(index%base); }
    return value-.5f;
}

static inline id<MTLTexture> g3FXTexture(id<MTLDevice> device,MTLPixelFormat format,G3PlayExtent size,MTLTextureUsage usage) {
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
        width:size.width height:size.height mipmapped:NO];
    d.usage=usage|MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    d.storageMode=MTLStorageModePrivate;
    return [device newTextureWithDescriptor:d];
}

// The temporal scaler samples these views until VideoOut feedback. Resolve
// allocation identity before choosing a path so a view cannot alias output.
typedef enum { G3TemporalConvert, G3TemporalDirectDepth, G3TemporalDirectBoth } G3TemporalPath;

static inline id<MTLTexture> g3TemporalRoot(id<MTLTexture> image) {
    while (image.parentTexture) image=image.parentTexture;
    return image;
}

static inline BOOL g3TemporalReadable(id<MTLTexture> image,MTLTextureUsage required) {
    return image.storageMode==MTLStorageModePrivate && !image.buffer && !image.isFramebufferOnly &&
           (image.usage&(required|MTLTextureUsageShaderRead))==(required|MTLTextureUsageShaderRead);
}

// Only the serial VideoOut producer calls this object. The existing synchronous
// copy feedback retires all per-frame bindings before their next CPU update.
@interface G3TemporalOutput : NSObject {
@public
    id<MTL4FXTemporalScaler> scaler;
    FgFlow *flow;
    id<MTLComputePipelineState> inputs,vectors;
    id<MTL4ArgumentTable> inputArgs,motionArgs;
    id<MTLBuffer> parameters;
    id<MTLTexture> color,depth,motion;
    id<MTLResidencySet> resident;
    struct {
        uint64_t frame,projection;
        double time;
        float jitterX,jitterY;
        BOOL hadDepth,reversed,reset;
        G3TemporalPath path;
    } completed,pending;
}
- (void)detachTextures;
@end
@implementation G3TemporalOutput
- (void)detachTextures {
    scaler.colorTexture=nil;
    scaler.depthTexture=nil;
    scaler.motionTexture=nil;
    scaler.outputTexture=nil;
}
@end

static inline id<MTLComputePipelineState> g3TemporalPipeline(id<MTL4Compiler> compiler,id<MTLLibrary> library,
                                                           NSString *name,NSError **error) {
    MTL4LibraryFunctionDescriptor *fn=[MTL4LibraryFunctionDescriptor new];
    fn.library=library;
    fn.name=name;
    MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];
    desc.computeFunctionDescriptor=fn;
    return [compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:nil error:error];
}

static inline BOOL g3TemporalMatches(id<MTL4FXTemporalScaler> s,G3PlayExtent input,G3PlayExtent output) {
    return s && s.inputWidth==input.width && s.inputHeight==input.height &&
        s.outputWidth==output.width && s.outputHeight==output.height;
}

static inline id<MTL4FXTemporalScaler> g3TemporalScaler(id<MTLDevice> device,id<MTL4Compiler> compiler,
                                                       G3PlayExtent inSize,G3PlayExtent outSize,NSError **error) {
    MTLFXTemporalScalerDescriptor *desc=[MTLFXTemporalScalerDescriptor new];
    desc.inputWidth=inSize.width; desc.inputHeight=inSize.height;
    desc.outputWidth=outSize.width; desc.outputHeight=outSize.height;
    desc.colorTextureFormat=MTLPixelFormatBGRA8Unorm;
    desc.outputTextureFormat=MTLPixelFormatBGRA8Unorm;
    desc.depthTextureFormat=MTLPixelFormatR32Float;
    desc.motionTextureFormat=MTLPixelFormatRG16Float;
    desc.autoExposureEnabled=NO;
    desc.requiresSynchronousInitialization=YES;
    id<MTL4FXTemporalScaler> s=[desc newTemporalScalerWithDevice:device compiler:compiler];
    if (!s) {
        if (error) *error=[NSError errorWithDomain:@"GOW3.MetalFX" code:2 userInfo:@{
            NSLocalizedDescriptionKey:[NSString stringWithFormat:@"MetalFX temporal setup failed for %u×%u → %u×%u",
                inSize.width,inSize.height,outSize.width,outSize.height]}];
        return nil;
    }
    return s;
}

// One build in flight per screen. The worker owns its compiler and never
// accesses live scene textures, presentation state or the PM4 producer.
@interface G3TemporalPreparation : NSObject {
@public
    dispatch_group_t group;
    double queuedAt; // Producer clock for diagnostics.
    id<MTL4FXTemporalScaler> scaler;
    NSError *failure;
}
@end
@implementation G3TemporalPreparation
@end

static inline G3TemporalPreparation *g3PrepareTemporal(id<MTLDevice> device,G3PlayExtent input,G3PlayExtent output) {
    G3TemporalPreparation *job=[G3TemporalPreparation new];
    job->group=dispatch_group_create();
    dispatch_group_async(job->group,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            NSError *error=nil;
            id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
            if (compiler) job->scaler=g3TemporalScaler(device,compiler,input,output,&error);
            if (!job->scaler) job->failure=error ?: [NSError errorWithDomain:@"GOW3.MetalFX" code:3 userInfo:nil];
        }
    });
    return job;
}

// Poll on the producer. A completed, superseded request may be discarded,
// but compiler errors are always reported, even if the user changed modes.
static inline BOOL g3PollTemporal(G3TemporalPreparation *__strong *building,
                                  G3TemporalPreparation *__strong *ready,NSError **error) {
    G3TemporalPreparation *job=*building;
    *ready=nil;
    if (!job || dispatch_group_wait(job->group,DISPATCH_TIME_NOW)) return YES;
    *building=nil;
    if (job->failure) {
        if (error) *error=job->failure;
        return NO;
    }
    *ready=job;
    return YES;
}

// Keep only the compiled scaler while inactive. Each activation gets fresh
// motion history, and resets MetalFX on the first frame.
static inline G3TemporalOutput *g3NewTemporal(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> library,
                                            id<MTL4FXTemporalScaler> s,G3RGMode mode,NSError **error) {
    G3PlayExtent inSize={(unsigned)s.inputWidth,(unsigned)s.inputHeight};
    G3TemporalOutput *t=[G3TemporalOutput new];
    t->scaler=s;
    s.fence=[device newFence];
    t->color=g3FXTexture(device,s.colorTextureFormat,inSize,s.colorTextureUsage);
    t->depth=g3FXTexture(device,s.depthTextureFormat,inSize,s.depthTextureUsage);
    t->motion=g3FXTexture(device,s.motionTextureFormat,inSize,s.motionTextureUsage);
    t->parameters=[device newBufferWithLength:512 options:MTLResourceStorageModeShared];
    if (!s.fence || !t->color || !t->depth || !t->motion || !t->parameters) return nil;
    id<MTLLibrary> matcher=g3FlowLibrary(device,error);
    if (!matcher) return nil;
    t->flow=fg_flow_create(device,compiler,matcher,inSize.width,inSize.height,YES,mode,error);
    if (!t->flow) return nil;
    if (t->flow->layout.native) {
        // These never change for the lifetime of a scaler. Only the two
        // external inputs and the output ring slot need per-frame residency.
        for (id<MTLAllocation> a in @[t->parameters,t->color,t->depth,t->motion])
            [t->flow->resident addAllocation:a];
        [t->flow->resident commit];
        t->resident=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
        if (!t->resident) return nil;
    }
    t->inputs=g3TemporalPipeline(compiler,library,@"g3_temporal_inputs",error);
    t->vectors=g3TemporalPipeline(compiler,library,@"g3_temporal_vectors",error);
    if (!t->inputs || !t->vectors) return nil;
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxTextureBindCount=4;
    layout.maxBufferBindCount=1;
    t->inputArgs=[device newArgumentTableWithDescriptor:layout error:error];
    t->motionArgs=[device newArgumentTableWithDescriptor:layout error:error];
    if (!t->inputArgs || !t->motionArgs) return nil;
    [t->inputArgs setTexture:t->color.gpuResourceID atIndex:2];
    [t->inputArgs setTexture:t->depth.gpuResourceID atIndex:3];
    [t->inputArgs setAddress:t->parameters.gpuAddress atIndex:0];
    [t->motionArgs setTexture:t->flow->pinned.gpuResourceID atIndex:0];
    [t->motionArgs setTexture:t->motion.gpuResourceID atIndex:1];
    [t->motionArgs setAddress:t->parameters.gpuAddress+256 atIndex:0];
    return t;
}

static inline BOOL g3TemporalDispatch(G3FlowPass *pass,id<MTLComputePipelineState> pipeline,
                                      id<MTL4ArgumentTable> args,id<MTLTexture> color,BOOL beforeScaler) {
    id<MTL4ComputeCommandEncoder> enc=fg_flow_step(pass,MTLStageDispatch);
    if (!enc) return NO;
    [enc setComputePipelineState:pipeline];
    [enc setArgumentTable:args];
    [enc dispatchThreads:MTLSizeMake(color.width,color.height,1) threadsPerThreadgroup:MTLSizeMake(16,8,1)];
    if (beforeScaler) [enc barrierAfterStages:MTLStageDispatch beforeQueueStages:MTLStageAll
                          visibilityOptions:MTL4VisibilityOptionDevice];
    return YES;
}

static inline BOOL g3TemporalEncode(G3TemporalOutput *t,id<MTL4CommandBuffer> cb,G3TemporalSource *scene,
                                    id<MTLTexture> view,id<MTLTexture> output,float gamma,double now,NSError **error) {
    if (!t || !cb || !scene || !scene->frame || t->pending.frame || !isfinite(now) ||
        !isfinite(gamma) || gamma<=0) return NO;
    id<MTL4FXTemporalScaler> s=t->scaler;
    FgFlow *flow=t->flow;
    const __typeof__(t->completed) last=t->completed;
    BOOL hasDepth=scene->depth!=nil;
    BOOL reset=!last.frame || scene->frame!=last.frame+1 || last.projection!=scene->projection ||
        hasDepth!=last.hadDepth || scene->reversed!=last.reversed || now<=last.time || now-last.time>.2;
    id<MTLTexture> plane=scene->depth ?: view;
    if (!view || !output || view.width!=s.inputWidth || view.height!=s.inputHeight ||
        view.device!=flow->resident.device || plane.device!=view.device || output.device!=view.device ||
        view.textureType!=MTLTextureType2D || plane.textureType!=MTLTextureType2D ||
        view.pixelFormat!=s.colorTextureFormat || (hasDepth && plane.pixelFormat!=s.depthTextureFormat) ||
        !fg_flow_image(t->color,flow) || output.textureType!=MTLTextureType2D ||
        output.pixelFormat!=s.outputTextureFormat || output.width!=s.outputWidth || output.height!=s.outputHeight ||
        plane.width!=view.width || plane.height!=view.height || output.parentTexture || output.buffer ||
        g3TemporalRoot(view)==output || g3TemporalRoot(plane)==output) return NO;
    G3TemporalPath path=G3TemporalConvert;
    if (flow->layout.native && hasDepth && !plane.parentTexture && g3TemporalReadable(plane,s.depthTextureUsage)) {
        path=G3TemporalDirectDepth;
        if (gamma==1.f && g3TemporalReadable(view,s.colorTextureUsage)) path=G3TemporalDirectBoth;
    }
    id<MTLTexture> color=path==G3TemporalDirectBoth ? view : t->color;
    id<MTLTexture> depth=path==G3TemporalConvert ? t->depth : plane;
    if (flow->layout.native) {
        [t->resident removeAllAllocations];
    } else {
        t->resident=[view.device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
        if (!t->resident) return NO;
        for (id<MTLAllocation> a in @[t->parameters,t->color,t->depth,t->motion])
            [t->resident addAllocation:a];
    }
    [t->resident addAllocation:g3TemporalRoot(view)];
    if (hasDepth) [t->resident addAllocation:g3TemporalRoot(plane)];
    [t->resident addAllocation:output];
    [t->resident commit];
    [cb useResidencySet:t->resident];
    if (path!=G3TemporalDirectBoth) {
        [t->inputArgs setTexture:view.gpuResourceID atIndex:0];
        [t->inputArgs setTexture:plane.gpuResourceID atIndex:1];
    }
    float *params=t->parameters.contents;
    params[0]=gamma; params[1]=hasDepth; params[2]=path==G3TemporalDirectDepth;
    // The input conversion, flow pyramid, vector conversion and their
    // inter-stage barriers all precede MetalFX in this command buffer.
    G3FlowPlan plan=g3FlowPlan(flow->layout,flow->seq,scene->frame,last.frame,reset,false);
    plan.dispatches+=path==G3TemporalDirectBoth ? 1 : 2;
    params[64]=plan.match;
    params[65]=last.jitterX-scene->jitterX;
    params[66]=last.jitterY-scene->jitterY;
    [cb useResidencySet:flow->resident];
    G3FlowPass pass={.cb=cb,.native=flow->layout.native};
    BOOL ok=(path==G3TemporalDirectBoth || g3TemporalDispatch(&pass,t->inputs,t->inputArgs,color,NO)) &&
        fg_flow_match(&pass,flow,plan,color,nil) &&
        g3TemporalDispatch(&pass,t->vectors,t->motionArgs,color,YES);
    if (!fg_flow_finish(&pass,flow,plan,ok)) return NO;
    s.colorTexture=color;
    s.inputContentWidth=color.width;
    s.inputContentHeight=color.height;
    s.depthTexture=depth;
    s.motionTexture=t->motion;
    s.outputTexture=output;
    s.motionVectorScaleX=s.motionVectorScaleY=1;
    s.jitterOffsetX=scene->jitterX;
    s.jitterOffsetY=scene->jitterY;
    s.depthReversed=scene->reversed;
    s.preExposure=1;
    s.reset=reset || !plan.match;
    [s encodeToCommandBuffer:cb];
    t->pending=(__typeof__(t->pending)){.frame=scene->frame,.time=now,.projection=scene->projection,
        .jitterX=scene->jitterX,.jitterY=scene->jitterY,.hadDepth=hasDepth,.reversed=scene->reversed,.reset=reset || !plan.match,.path=path};
    return YES;
}

// The serial VideoOut producer calls this only after successful GPU feedback.
// A failed or unsubmitted copy keeps the pending slot unavailable.
static inline BOOL g3TemporalComplete(G3TemporalOutput *t,uint64_t frame,id<MTLTexture> output) {
    if (!t || !frame || t->pending.frame!=frame || !output || t->scaler.outputTexture!=output) return NO;
    fg_flow_advance(t->flow,frame,t->pending.reset);
    if (t->pending.path!=G3TemporalConvert) t->scaler.depthTexture=nil;
    if (t->pending.path==G3TemporalDirectBoth) t->scaler.colorTexture=nil;
    t->completed=t->pending;
    t->pending=(__typeof__(t->pending)){0};
    return YES;
}

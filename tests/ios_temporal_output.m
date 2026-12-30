// SPDX-License-Identifier: GPL-2.0-or-later
#import "TemporalOutput.h"
#import "SpatialOutput.h"
#include <assert.h>

static unsigned compared,unequal;
static BOOL repeatReference,fullAudit,privateScene;
static double submitAndWait(id<MTL4CommandBuffer> cb,id<MTL4CommandQueue> queue) {
    [cb endCommandBuffer];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    MTL4CommitOptions *options=[MTL4CommitOptions new];
    __block double us=0;
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        if (feedback.error) NSLog(@"%@",feedback.error);
        assert(!feedback.error);
        us=1.e6*(feedback.GPUEndTime-feedback.GPUStartTime);
        dispatch_semaphore_signal(done);
    }];
    const id<MTL4CommandBuffer> batch[]={cb};
    [queue commit:batch count:1 options:options];
    assert(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC)));
    return us;
}

// One complete gamma dispatch per submission. Change only the uniform
// controlling depth materialization and exclude upload and readback times.
static void conversion(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,G3PlayExtent size) {
    NSError *error=nil;
    id<MTLComputePipelineState> pso=g3TemporalPipeline(compiler,lib,@"g3_temporal_inputs",&error);
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTL4CommandBuffer> cb=[device newCommandBuffer];
    id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxTextureBindCount=4;
    layout.maxBufferBindCount=1;
    id<MTL4ArgumentTable> args=[device newArgumentTableWithDescriptor:layout error:&error];
    id<MTLBuffer> params=[device newBufferWithLength:256 options:MTLResourceStorageModeShared];
    NSUInteger pitch=4*size.width,bytes=pitch*size.height;
    id<MTLBuffer> src=[device newBufferWithLength:bytes*2 options:MTLResourceStorageModeShared];
    id<MTLBuffer> dst=[device newBufferWithLength:bytes*2 options:MTLResourceStorageModeShared];
    assert(pso && queue && allocator && cb && set && args && params && src && dst);
    for (id<MTLAllocation> a in @[params,src,dst]) [set addAllocation:a];
    for (NSUInteger j=0;j<bytes/4;j++) {
        ((uint32_t *)src.contents)[j]=0xff000000u | ((j*7919u)&0xffffffu);
        ((float *)src.contents)[bytes/4+j]=(float)(j%1024)/1024.f;
    }
    id<MTLTexture> textures[4];
    for (unsigned i=0;i<4;i++) {
        textures[i]=g3FXTexture(device,i%2 ? MTLPixelFormatR32Float : MTLPixelFormatBGRA8Unorm,size,0);
        assert(textures[i]);
        [set addAllocation:textures[i]];
        [args setTexture:textures[i].gpuResourceID atIndex:i];
    }
    [set commit];
    [args setAddress:params.gpuAddress atIndex:0];
    [cb beginCommandBufferWithAllocator:allocator];
    [cb useResidencySet:set];
    id<MTL4ComputeCommandEncoder> upload=[cb computeCommandEncoder];
    for (unsigned i=0;i<2;i++)
        [upload copyFromBuffer:src sourceOffset:bytes*i sourceBytesPerRow:pitch sourceBytesPerImage:bytes
            sourceSize:MTLSizeMake(size.width,size.height,1) toTexture:textures[i]
            destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
    [upload endEncoding];
    submitAndWait(cb,queue);
    NSData *reference=nil;
    for (unsigned i=0;i<272;i++) @autoreleasepool {
        BOOL direct=(i%4==1 || i%4==2);
        const float values[]={1.05f,1.f,direct,0.f};
        memcpy(params.contents,values,sizeof(values));
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        G3FlowPass pass={.cb=cb,.native=YES};
        assert(g3TemporalDispatch(&pass,pso,args,textures[2],NO));
        [pass.encoder endEncoding];
        double us=submitAndWait(cb,queue);
        assert(us>0 && isfinite(us));
        if (i>=16) printf("conversion %ux%u %u %u %.6f\n",size.width,size.height,i-16,direct,us);
        if (i>1) continue;
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        id<MTL4ComputeCommandEncoder> read=[cb computeCommandEncoder];
        for (unsigned j=0;j<2;j++)
            [read copyFromTexture:textures[j && direct ? 1 : 2+j] sourceSlice:0 sourceLevel:0
                sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(size.width,size.height,1)
                toBuffer:dst destinationOffset:j*bytes destinationBytesPerRow:pitch destinationBytesPerImage:bytes];
        [read endEncoding];
        submitAndWait(cb,queue);
        if (!direct) reference=[NSData dataWithBytes:dst.contents length:2*bytes];
        else assert(reference && !memcmp(reference.bytes,dst.contents,2*bytes));
    }
}

enum { Fresh=1, Still=2, FlatDepth=4, NoJitter=8, StaticScene=16, Translation=32,
       Subpixel=64, Overlap=128, Gap=256, RoundMotion=512, OnlyX=1024, OnlyY=2048 };
// Replay the same immutable private textures twice. No flow kernels, spatial
// pass, command-buffer overlap or texture reuse between input frames.
static void isolated(id<MTLDevice> device,id<MTL4Compiler> compiler,G3PlayExtent input,
                     G3PlayExtent target,NSArray<NSData *> *baseline,unsigned control) {
    NSError *error=nil;
    id<MTL4FXTemporalScaler> s=g3TemporalScaler(device,compiler,input,target,&error);
    assert(s);
    s.fence=[device newFence];
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTL4CommandBuffer> cb=[device newCommandBuffer];
    id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    id<MTLTexture> images[3][3];
    MTLPixelFormat formats[]={s.colorTextureFormat,s.depthTextureFormat,s.motionTextureFormat};
    MTLTextureUsage usages[]={s.colorTextureUsage,s.depthTextureUsage,s.motionTextureUsage};
    id<MTLTexture> out=g3FXTexture(device,s.outputTextureFormat,target,s.outputTextureUsage);
    [set addAllocation:out];
    size_t bytes=4*target.width*target.height;
    id<MTLBuffer> readback=[device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    [set addAllocation:readback];
    id<MTLBuffer> uploads[3][3];
    for (unsigned i=0;i<3;i++) for (unsigned j=0;j<3;j++) {
        NSData *data=baseline[(control&StaticScene ? 0 : i*4)+j];
        assert(data.length==4*input.width*input.height);
        if ((j==1 && (control&FlatDepth)) || (j==2 && (control&(Still|Translation|Subpixel|Overlap|Gap|RoundMotion|OnlyX|OnlyY)))) {
            NSMutableData *override=[NSMutableData dataWithLength:data.length];
            for (NSUInteger p=0;p<data.length/4;p++) {
                if (j==1) ((float *)override.mutableBytes)[p]=.25f;
                else if (i) {
                    const __fp16 *v=(const __fp16 *)data.bytes+2*p;
                    __fp16 *mv=(__fp16 *)override.mutableBytes+2*p;
                    // Both sides map back into the previous frame. Moving
                    // only the right half left overlaps six columns. Moving
                    // only the left half leaves the same six columns empty.
                    BOOL left=p%input.width<input.width/2-30+6*(i+1);
                    if ((control&Translation) || ((control&Overlap) && !left) || ((control&Gap) && left)) mv[0]=-6;
                    if (control&Subpixel) { mv[0]=-6.25; mv[1]=.33; }
                    if (control&RoundMotion) { mv[0]=roundf(v[0]); mv[1]=roundf(v[1]); }
                    if (control&OnlyX) mv[0]=v[0];
                    if (control&OnlyY) mv[1]=v[1];
                }
            }
            data=override;
        }
        uploads[i][j]=[device newBufferWithBytes:data.bytes length:data.length options:MTLResourceStorageModeShared];
        images[i][j]=g3FXTexture(device,formats[j],input,usages[j]);
        [set addAllocation:uploads[i][j]];
        [set addAllocation:images[i][j]];
    }
    [set commit];
    [cb beginCommandBufferWithAllocator:allocator];
    [cb useResidencySet:set];
    id<MTL4ComputeCommandEncoder> upload=[cb computeCommandEncoder];
    for (unsigned i=0;i<3;i++) for (unsigned j=0;j<3;j++)
        [upload copyFromBuffer:uploads[i][j] sourceOffset:0 sourceBytesPerRow:4*input.width
            sourceBytesPerImage:4*input.width*input.height sourceSize:MTLSizeMake(input.width,input.height,1)
            toTexture:images[i][j] destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
    [upload endEncoding];
    submitAndWait(cb,queue);
    NSData *first[3];
    for (unsigned trial=0;trial<2;trial++) for (unsigned i=0;i<3;i++) {
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        if ((control&Fresh) && trial && i==0) {
            id<MTL4FXTemporalScaler> next=g3TemporalScaler(device,compiler,input,target,&error);
            assert(next && next!=s);
            s=next;
            s.fence=[device newFence];
        }
        s.colorTexture=images[i][0]; s.depthTexture=images[i][1]; s.motionTexture=images[i][2];
        s.outputTexture=out;
        s.inputContentWidth=input.width; s.inputContentHeight=input.height;
        s.motionVectorScaleX=s.motionVectorScaleY=1;
        s.jitterOffsetX=g3Halton(i+1,2); s.jitterOffsetY=g3Halton(i+1,3);
        if (control&NoJitter) s.jitterOffsetX=s.jitterOffsetY=0;
        s.depthReversed=NO; s.preExposure=1; s.reset=i==0;
        [s encodeToCommandBuffer:cb];
        submitAndWait(cb,queue);
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        id<MTL4ComputeCommandEncoder> copy=[cb computeCommandEncoder];
        [copy copyFromTexture:out sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(target.width,target.height,1) toBuffer:readback destinationOffset:0
            destinationBytesPerRow:4*target.width destinationBytesPerImage:bytes];
        [copy endEncoding];
        submitAndWait(cb,queue);
        NSData *result=[NSData dataWithBytes:readback.contents length:bytes];
        if (!trial) first[i]=result;
        else {
            ++compared;
            BOOL same=[first[i] isEqualToData:result];
            unequal+=!same;
            const uint8_t *a=first[i].bytes,*b=result.bytes;
            unsigned peak=0,changed=0;
            for (size_t j=0;j<bytes;++j) if (a[j]!=b[j]) {
                ++changed;
                unsigned delta=abs((int)a[j]-b[j]);
                peak=MAX(peak,delta);
            }
            fprintf(stderr,"isolated MetalFX control=%u frame=%u exact=%d changed=%u peak=%u\n",
                    control,i+1,same,changed,peak);
        }
    }
}

static void sequence(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,G3UpscaleMode mode,
                     G3PlayExtent input,G3PlayExtent target,G3RGMode graphMode,NSMutableArray<NSData *> *baseline) {
    BOOL record=!baseline.count;
    unsigned width=target.width;
    G3UpscalePlan plan=g3UpscalePlan(mode,input.width,input.height,target.width,target.height);
    NSError *error=nil;
    id<MTL4FXTemporalScaler> scaler=nil;
    if (g3RGExecuting(graphMode)) {
        G3TemporalPreparation *job=g3PrepareTemporal(device,input,plan.temporal);
        assert(!dispatch_group_wait(job->group,dispatch_time(DISPATCH_TIME_NOW,30*NSEC_PER_SEC)));
        G3TemporalPreparation *ready=nil;
        assert(g3PollTemporal(&job,&ready,&error) && !job && ready && !error);
        scaler=ready->scaler;
    } else scaler=g3TemporalScaler(device,compiler,input,plan.temporal,&error);
    assert(g3TemporalMatches(scaler,input,plan.temporal));
    assert(!g3TemporalMatches(scaler,(G3PlayExtent){input.width-1,input.height},plan.temporal));
    assert(!g3TemporalMatches(scaler,input,(G3PlayExtent){plan.temporal.width+1,plan.temporal.height}));
    G3TemporalOutput *t=g3NewTemporal(device,compiler,lib,scaler,graphMode,&error);
    if (!t) NSLog(@"%@",error);
    assert(t && !t->flow->picked && !t->flow->history[0]);
    id<MTLTexture> out=g3FXTexture(device,MTLPixelFormatBGRA8Unorm,plan.temporal,t->scaler.outputTextureUsage);
    id<MTL4FXSpatialScaler> spatial=plan.spatial ? g3SpatialScaler(nil,compiler,out,target,&error) : nil;
    assert(out && (spatial!=nil)==plan.spatial);
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:input.width height:input.height mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=MTLTextureUsageShaderRead;
    id<MTLTexture> image=[device newTextureWithDescriptor:d];
    d.pixelFormat=MTLPixelFormatR32Float;
    id<MTLTexture> z=[device newTextureWithDescriptor:d];
    id<MTLTexture> zCheck=[device newTextureWithDescriptor:d];
    id<MTLTexture> physical=nil,view=image,planeZ=z;
    if (privateScene) {
        physical=g3FXTexture(device,MTLPixelFormatBGRA8Unorm_sRGB,input,MTLTextureUsagePixelFormatView);
        view=[physical newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm textureType:MTLTextureType2D
                 levels:NSMakeRange(0,1) slices:NSMakeRange(0,1)
                 swizzle:MTLTextureSwizzleChannelsMake(MTLTextureSwizzleBlue,MTLTextureSwizzleGreen,
                    MTLTextureSwizzleRed,MTLTextureSwizzleAlpha)];
        planeZ=g3FXTexture(device,MTLPixelFormatR32Float,input,0);
        assert(physical && view && planeZ);
    }
    d.pixelFormat=MTLPixelFormatBGRA8Unorm;
    id<MTLTexture> colorCheck=[device newTextureWithDescriptor:d];
    d.pixelFormat=MTLPixelFormatRG16Float;
    id<MTLTexture> vectors=[device newTextureWithDescriptor:d];
    d.pixelFormat=MTLPixelFormatBGRA8Unorm;
    d.width=target.width; d.height=target.height;
    id<MTLTexture> pixels=[device newTextureWithDescriptor:d];
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTL4CommandBuffer> cb=[device newCommandBuffer];
    id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    if (spatial) [set addAllocation:spatial.outputTexture];
    [set addAllocation:pixels];
    [set addAllocation:vectors];
    [set addAllocation:zCheck];
    id<MTLBuffer> scratch=nil;
    if (privateScene) {
        // Seed both unused conversion targets before the pass, then read
        // them before the verification shader samples the swizzled view.
        scratch=[device newBufferWithLength:8*input.width*input.height options:MTLResourceStorageModeShared];
        assert(scratch);
        [set addAllocation:scratch];
        for (id<MTLAllocation> a in @[image,z,physical,planeZ]) [set addAllocation:a];
    }
    [set addAllocation:colorCheck];
    [set commit];
    size_t pitch=input.width*sizeof(uint32_t);
    NSMutableData *rgba=[NSMutableData dataWithLength:input.height*pitch];
    NSMutableData *plane=[NSMutableData dataWithLength:input.height*pitch];
    uint32_t *color=rgba.mutableBytes;
    float *depth=plane.mutableBytes;
    G3TemporalSource *scene=[G3TemporalSource new];
    id<MTLResidencySet> resident=t->resident;
    for (unsigned i=1;i<=6;i++) @autoreleasepool {
        if (i==4) { // Leave temporal mode and re-enter at the same size.
            [t detachTextures];
            assert(!scaler.colorTexture && !scaler.depthTexture && !scaler.motionTexture && !scaler.outputTexture);
            t=g3NewTemporal(device,compiler,lib,scaler,graphMode,&error);
            assert(t && t->scaler==scaler && !t->completed.frame);
            resident=t->resident;
        }
        scene->frame=i+(i>=5);
        scene->depth=i==6 ? nil : planeZ;
        scene->jitterX=g3Halton(i,2);
        scene->jitterY=g3Halton(i,3);
        for (unsigned y=0;y<input.height;y++) for (unsigned x=0;x<input.width;x++) {
            BOOL left=x<input.width/2-30+6*i;
            color[y*input.width+x]=left ? 0xff282828 : 0xffc8c8c8;
            if (privateScene && y<32) color[y*input.width+x]=0xff000000 | ((x&255)<<16) | (y<<8) | ((255-x)&255);
            depth[y*input.width+x]=left ? .25f : .95f;
        }
        MTLRegion r=MTLRegionMake2D(0,0,input.width,input.height);
        [image replaceRegion:r mipmapLevel:0 withBytes:color bytesPerRow:pitch];
        [z replaceRegion:r mipmapLevel:0 withBytes:depth bytesPerRow:pitch];
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        float gamma=privateScene && (i==2 || i==4) ? 1.05f : 1.f;
        if (privateScene) {
            id<MTL4ComputeCommandEncoder> upload=[cb computeCommandEncoder];
            orderedCompute(upload);
            memset(scratch.contents,0x35+i,scratch.length);
            for (id<MTLTexture> dest in @[t->depth,t->color])
                [upload copyFromBuffer:scratch sourceOffset:0 sourceBytesPerRow:pitch
                     sourceBytesPerImage:pitch*input.height sourceSize:MTLSizeMake(input.width,input.height,1)
                     toTexture:dest destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
            [upload copyFromTexture:image toTexture:physical];
            [upload copyFromTexture:z toTexture:planeZ];
            [upload endEncoding];
        }
        assert(!g3TemporalEncode(t,cb,scene,view,view,gamma,i/60.,&error));
        assert(g3TemporalEncode(t,cb,scene,view,out,gamma,i/60.,&error));
        assert(!g3TemporalEncode(t,cb,scene,view,out,gamma,i/60.,&error));
        G3TemporalPath expectedPath=privateScene && scene->depth && graphMode==G3RGStrict ?
            (gamma==1 ? G3TemporalDirectBoth : G3TemporalDirectDepth) : G3TemporalConvert;
        assert(t->pending.path==expectedPath);
        assert(scaler.colorTexture==(expectedPath==G3TemporalDirectBoth ? view : t->color));
        assert(scaler.depthTexture==(expectedPath==G3TemporalConvert ? t->depth : planeZ));
        assert(t->pending.frame==scene->frame && t->completed.frame!=scene->frame);
        if (graphMode==G3RGStrict) {
            assert(t->flow->lastEncoders==1 && t->resident==resident);
            assert(t->resident.allocationCount==(scene->depth ? 3u : 2u));
        } else assert(t->flow->lastEncoders==((i==2 || i==3) ? 12u+t->flow->layout.top : 7u));
        const float *params=t->parameters.contents;
        assert(params[64]==(i>=2 && i<=3)); // New history after a gap or 2D transition.
        if (spatial) {
            id<MTL4ComputeCommandEncoder> order=[cb computeCommandEncoder];
            orderedCompute(order);
            [order barrierAfterStages:MTLStageDispatch|MTLStageBlit beforeQueueStages:MTLStageAll visibilityOptions:MTL4VisibilityOptionDevice];
            [order endEncoding];
            spatial.colorTexture=out;
            [spatial encodeToCommandBuffer:cb];
        }
        unsigned preserved=expectedPath==G3TemporalDirectBoth ? 2 : expectedPath==G3TemporalDirectDepth ? 1 : 0;
        if (preserved) {
            id<MTL4ComputeCommandEncoder> check=[cb computeCommandEncoder];
            orderedCompute(check);
            for (unsigned p=0;p<preserved;p++)
                [check copyFromTexture:p ? t->color : t->depth sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                    sourceSize:MTLSizeMake(input.width,input.height,1) toBuffer:scratch destinationOffset:p*pitch*input.height
                    destinationBytesPerRow:pitch destinationBytesPerImage:pitch*input.height];
            [check endEncoding];
        }
        if (expectedPath==G3TemporalDirectBoth) {
            // A blit of a swizzled view reads raw storage. Sample the actual
            // bound view after MetalFX to compare the logical color bytes.
            [t->inputArgs setTexture:scaler.colorTexture.gpuResourceID atIndex:0];
            [t->inputArgs setTexture:scaler.depthTexture.gpuResourceID atIndex:1];
            G3FlowPass verify={.cb=cb};
            assert(g3TemporalDispatch(&verify,t->inputs,t->inputArgs,t->color,NO));
            [verify.encoder endEncoding];
        }
        id<MTL4ComputeCommandEncoder> blit=[cb computeCommandEncoder];
        orderedCompute(blit);
        [blit copyFromTexture:spatial ? spatial.outputTexture : out toTexture:pixels];
        [blit copyFromTexture:t->motion toTexture:vectors];
        [blit copyFromTexture:scaler.depthTexture toTexture:zCheck];
        [blit copyFromTexture:t->color toTexture:colorCheck];
        [blit endEncoding];
        submitAndWait(cb,queue);
        for (NSUInteger j=0;j<preserved*pitch*input.height;j++)
            assert(((const unsigned char *)scratch.contents)[j]==0x35+i);
        assert(!g3TemporalComplete(t,scene->frame+1,out));
        assert(!g3TemporalComplete(t,scene->frame,image));
        assert(g3TemporalComplete(t,scene->frame,out));
        assert(!g3TemporalComplete(t,scene->frame,out));
        assert(t->completed.frame==scene->frame && !t->pending.frame && t->completed.path==expectedPath);
        if (expectedPath!=G3TemporalConvert) assert(!scaler.depthTexture);
        if (expectedPath==G3TemporalDirectBoth) assert(!scaler.colorTexture);
        id<MTLTexture> planes[]={colorCheck,zCheck,vectors,pixels};
        for (unsigned planeIndex=0;planeIndex<4;planeIndex++) {
            id<MTLTexture> texture=planes[planeIndex];
            NSMutableData *data=[NSMutableData dataWithLength:4*texture.width*texture.height];
            [texture getBytes:data.mutableBytes bytesPerRow:4*texture.width
                   fromRegion:MTLRegionMake2D(0,0,texture.width,texture.height) mipmapLevel:0];
            if (planeIndex==1) {
                const float *depthValues=data.bytes;
                for (NSUInteger j=0;j<data.length/4;j++) assert(isfinite(depthValues[j]));
            } else if (planeIndex==2) {
                const uint16_t *halfBits=data.bytes;
                for (NSUInteger j=0;j<data.length/2;j++) assert((halfBits[j]&0x7c00)!=0x7c00);
            }
            // The normal test covers every input and every reset output.
            // The full audit additionally requires bit-exact history outputs.
            if (record) [baseline addObject:data];
            else if (!fullAudit && planeIndex==3 && params[64]) continue;
            else {
                NSData *expected=baseline[(i-1)*4+planeIndex];
                ++compared;
                if (![data isEqualToData:expected]) {
                    ++unequal;
                    const uint8_t *a=expected.bytes,*b=data.bytes;
                    unsigned changes[4]={0},peak=0;
                    NSUInteger first=data.length;
                    for (NSUInteger j=0;j<data.length;j++) if (a[j]!=b[j]) {
                        first=MIN(first,j);
                        ++changes[j%4];
                        unsigned delta=abs((int)a[j]-b[j]);
                        peak=MAX(peak,delta);
                    }
                    fprintf(stderr,"temporal mismatch mode=%u width=%u frame=%u plane=%u channels=%u,%u,%u,%u peak=%u first=%lu,%lu\n",
                            graphMode,width,i,planeIndex,changes[0],changes[1],changes[2],changes[3],peak,
                            (unsigned long)(first/4%texture.width),(unsigned long)(first/4/texture.width));
                }
                if (planeIndex<3) assert([data isEqualToData:expected]);
            }
        }
        uint8_t left[4],right[4];
        [pixels getBytes:left bytesPerRow:4 fromRegion:MTLRegionMake2D(width/4,80,1,1) mipmapLevel:0];
        [pixels getBytes:right bytesPerRow:4 fromRegion:MTLRegionMake2D(3*width/4,80,1,1) mipmapLevel:0];
        fprintf(stderr,"temporal %u->%u spatial=%d frame=%u pixels=%d,%d\n",input.width,width,plan.spatial,i,left[0],right[0]);
        assert(abs((int)left[0]-40)<10 && abs((int)right[0]-200)<10);
    }
}

static void exercise(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,G3UpscaleMode mode,
                     G3PlayExtent input,G3PlayExtent target) {
    @autoreleasepool {
        NSMutableArray<NSData *> *baseline=[NSMutableArray array];
        @autoreleasepool { sequence(device,compiler,lib,mode,input,target,G3RGReference,baseline); }
        assert(baseline.count==24);
        sequence(device,compiler,lib,mode,input,target,
                 repeatReference ? G3RGReference : G3RGStrict,baseline);
        fprintf(stderr,"paired motion and temporal %ux%u -> %ux%u frames=6\n",input.width,input.height,target.width,target.height);
    }
}

int main(int argc,char **argv) { @autoreleasepool {
    assert(argc==2);
    assert(!g3UpscalePlan(G3UpscaleHybrid,320,192,320,192).temporal.width);
    assert(!g3UpscalePlan(G3UpscaleHybrid,320,192,639,384).spatial);
    assert(!g3UpscalePlan(G3UpscaleHybrid,320,192,640,384).spatial);
    G3UpscalePlan split=g3UpscalePlan(G3UpscaleHybrid,320,192,641,384);
    assert(split.spatial && split.temporal.width==640 && split.temporal.height==384);
    assert(g3UpscalePlan(G3UpscaleHybrid,320,192,641,192).spatial);
    assert(!g3UpscalePlan(G3UpscaleTemporal,320,192,800,480).spatial);
    assert(g3UpscalePlan(G3UpscaleTemporal,320,192,800,480).temporal.width==800);
    assert(!g3UpscalePlan(G3UpscaleOff,320,192,800,480).temporal.width);
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    assert(g3SupportsUpscale(device,G3UpscaleHybrid));
    assert(!g3SupportsUpscale(device,(G3UpscaleMode)99));
    NSError *error=nil;
    id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
    id<MTLLibrary> lib=[device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&error];
    assert(compiler && lib);
    G3TemporalPreparation *pending=[G3TemporalPreparation new], *ready=nil;
    pending->group=dispatch_group_create();
    dispatch_group_enter(pending->group);
    assert(g3PollTemporal(&pending,&ready,&error) && pending && !ready && !error);
    NSError *failure=[NSError errorWithDomain:@"test" code:1 userInfo:nil];
    pending->failure=failure;
    dispatch_group_leave(pending->group);
    assert(!g3PollTemporal(&pending,&ready,&error) && !pending && !ready && error==failure);
    error=nil;
    // The 1080p iPhone Air drawable has an odd width. Spatial's rounded
    // intermediate width (2346) must never be the temporal cache key.
    G3PlayExtent air={1564,720},output={2345,1080};
    G3PlayExtent small={320,192};
    const char *audit=getenv("G3_TEST_TEMPORAL_AUDIT");
    if (audit && !strcmp(audit,"conversion")) {
        conversion(device,compiler,lib,(G3PlayExtent){960,620});
        conversion(device,compiler,lib,(G3PlayExtent){768,496});
        return 0;
    }
    BOOL matrix=audit && !strcmp(audit,"matrix");
    if (matrix || (audit && !strcmp(audit,"isolated"))) {
        NSMutableArray<NSData *> *baseline=[NSMutableArray array];
        G3PlayExtent target={480,288};
        @autoreleasepool { sequence(device,compiler,lib,G3UpscaleTemporal,small,target,G3RGReference,baseline); }
        unsigned controls[]={0,Fresh,Still,FlatDepth,NoJitter,Translation,Still|FlatDepth,Still|NoJitter,
                             FlatDepth|NoJitter,Still|FlatDepth|NoJitter,StaticScene,StaticScene|NoJitter,
                             StaticScene|FlatDepth|NoJitter,Fresh|Translation,Subpixel,Overlap,Gap,
                             RoundMotion,OnlyX,OnlyY,Overlap|FlatDepth,Gap|FlatDepth,
                             Overlap|FlatDepth|NoJitter,Gap|FlatDepth|NoJitter};
        unsigned count=matrix ? sizeof(controls)/sizeof(*controls) : 1;
        for (unsigned k=0;k<count;k++) @autoreleasepool {
            isolated(device,compiler,small,target,baseline,controls[k]);
        }
        fprintf(stderr,"isolated comparisons=%u unequal=%u\n",compared,unequal);
        assert(compared==3*count && !unequal);
        return 0;
    }
    repeatReference=audit && !strcmp(audit,"reference");
    fullAudit=audit!=NULL;
    assert(!audit || repeatReference || !strcmp(audit,"strict"));
    exercise(device,compiler,lib,G3UpscaleTemporal,air,output);
    for (unsigned width=480;width<=800;width+=160)
        exercise(device,compiler,lib,G3UpscaleHybrid,small,(G3PlayExtent){width,width*3/5});
    exercise(device,compiler,lib,G3UpscaleTemporal,small,(G3PlayExtent){800,480});
    for (unsigned i=0;i<3;i++)
        exercise(device,compiler,lib,G3UpscaleTemporal,i==1 ? (G3PlayExtent){1280,828} : (G3PlayExtent){960,620},
                 (G3PlayExtent){1672,1080});
    privateScene=YES;
    exercise(device,compiler,lib,G3UpscaleTemporal,small,(G3PlayExtent){480,288});
    fprintf(stderr,"temporal planes compared=%u unequal=%u\n",compared,unequal);
    assert(compared==(fullAudit ? 216u : 198u) && !unequal);
}}

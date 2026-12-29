// SPDX-License-Identifier: GPL-2.0-or-later
#import "TemporalOutput.h"
#import "SpatialOutput.h"
#include <assert.h>

static unsigned compared,unequal;
static BOOL repeatReference,fullAudit;
static void submitAndWait(id<MTL4CommandBuffer> cb,id<MTL4CommandQueue> queue) {
    [cb endCommandBuffer];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    MTL4CommitOptions *options=[MTL4CommitOptions new];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        if (feedback.error) NSLog(@"%@",feedback.error);
        assert(!feedback.error);
        dispatch_semaphore_signal(done);
    }];
    const id<MTL4CommandBuffer> batch[]={cb};
    [queue commit:batch count:1 options:options];
    assert(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC)));
}

// Replay the same immutable private textures twice. No flow kernels, spatial
// pass, command-buffer overlap or texture reuse between input frames.
static void isolated(id<MTLDevice> device,id<MTL4Compiler> compiler,G3PlayExtent input,
                     G3PlayExtent target,NSArray<NSData *> *baseline) {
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
        NSData *data=baseline[i*4+j];
        assert(data.length==4*input.width*input.height);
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
        s.colorTexture=images[i][0]; s.depthTexture=images[i][1]; s.motionTexture=images[i][2];
        s.outputTexture=out;
        s.inputContentWidth=input.width; s.inputContentHeight=input.height;
        s.motionVectorScaleX=s.motionVectorScaleY=1;
        s.jitterOffsetX=g3Halton(i+1,2); s.jitterOffsetY=g3Halton(i+1,3);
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
            fprintf(stderr,"isolated MetalFX frame=%u exact=%d\n",i+1,same);
        }
    }
}

static void sequence(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,G3UpscaleMode mode,
                     G3PlayExtent input,G3PlayExtent target,G3RGMode graphMode,NSMutableArray<NSData *> *baseline) {
    BOOL record=!baseline.count;
    unsigned width=target.width;
    G3UpscalePlan plan=g3UpscalePlan(mode,input.width,input.height,target.width,target.height);
    NSError *error=nil;
    id<MTL4FXTemporalScaler> scaler=g3TemporalScaler(device,compiler,input,plan.temporal,&error);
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
        scene->depth=i==6 ? nil : z;
        scene->jitterX=g3Halton(i,2);
        scene->jitterY=g3Halton(i,3);
        for (unsigned y=0;y<input.height;y++) for (unsigned x=0;x<input.width;x++) {
            BOOL left=x<input.width/2-30+6*i;
            color[y*input.width+x]=left ? 0xff282828 : 0xffc8c8c8;
            depth[y*input.width+x]=left ? .25f : .95f;
        }
        MTLRegion r=MTLRegionMake2D(0,0,input.width,input.height);
        [image replaceRegion:r mipmapLevel:0 withBytes:color bytesPerRow:pitch];
        [z replaceRegion:r mipmapLevel:0 withBytes:depth bytesPerRow:pitch];
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        assert(!g3TemporalEncode(t,cb,scene,image,image,1,i/60.,&error));
        assert(g3TemporalEncode(t,cb,scene,image,out,1,i/60.,&error));
        assert(!g3TemporalEncode(t,cb,scene,image,out,1,i/60.,&error));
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
        id<MTL4ComputeCommandEncoder> blit=[cb computeCommandEncoder];
        orderedCompute(blit);
        [blit copyFromTexture:spatial ? spatial.outputTexture : out toTexture:pixels];
        [blit copyFromTexture:t->motion toTexture:vectors];
        [blit copyFromTexture:t->depth toTexture:zCheck];
        [blit copyFromTexture:t->color toTexture:colorCheck];
        [blit endEncoding];
        submitAndWait(cb,queue);
        assert(!g3TemporalComplete(t,scene->frame+1,out));
        assert(!g3TemporalComplete(t,scene->frame,image));
        assert(g3TemporalComplete(t,scene->frame,out));
        assert(!g3TemporalComplete(t,scene->frame,out));
        assert(t->completed.frame==scene->frame && !t->pending.frame);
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
    // The 1080p iPhone Air drawable has an odd width. Spatial's rounded
    // intermediate width (2346) must never be the temporal cache key.
    G3PlayExtent air={1564,720},output={2345,1080};
    G3PlayExtent small={320,192};
    const char *audit=getenv("G3_TEST_TEMPORAL_AUDIT");
    if (audit && !strcmp(audit,"isolated")) {
        NSMutableArray<NSData *> *baseline=[NSMutableArray array];
        G3PlayExtent target={480,288};
        @autoreleasepool { sequence(device,compiler,lib,G3UpscaleTemporal,small,target,G3RGReference,baseline); }
        isolated(device,compiler,small,target,baseline);
        assert(compared==3 && !unequal);
        return 0;
    }
    repeatReference=audit && !strcmp(audit,"reference");
    fullAudit=audit!=NULL;
    assert(!audit || repeatReference || !strcmp(audit,"strict"));
    exercise(device,compiler,lib,G3UpscaleTemporal,air,output);
    for (unsigned width=480;width<=800;width+=160)
        exercise(device,compiler,lib,G3UpscaleHybrid,small,(G3PlayExtent){width,width*3/5});
    exercise(device,compiler,lib,G3UpscaleTemporal,small,(G3PlayExtent){800,480});
    fprintf(stderr,"temporal planes compared=%u unequal=%u\n",compared,unequal);
    assert(compared==(fullAudit ? 120u : 110u) && !unequal);
}}

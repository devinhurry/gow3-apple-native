// SPDX-License-Identifier: GPL-2.0-or-later
#import "TemporalOutput.h"
#import "SpatialOutput.h"
#include <assert.h>

static void exercise(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,G3UpscaleMode mode,unsigned width) {
    G3PlayExtent input={320,192}, target={width,width*3/5};
    G3UpscalePlan plan=g3UpscalePlan(mode,input.width,input.height,target.width,target.height);
    NSError *error=nil;
    G3TemporalOutput *t=g3NewTemporal(device,compiler,lib,input,plan.temporal,&error);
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
    d.pixelFormat=MTLPixelFormatBGRA8Unorm;
    d.width=target.width; d.height=target.height;
    id<MTLTexture> pixels=[device newTextureWithDescriptor:d];
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTL4CommandBuffer> cb=[device newCommandBuffer];
    id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    if (spatial) [set addAllocation:spatial.outputTexture];
    [set addAllocation:pixels];
    [set commit];
    uint32_t color[192][320];
    float depth[192][320];
    G3TemporalSource *scene=[G3TemporalSource new];
    for (unsigned i=1;i<=6;i++) {
        scene->frame=i+(i>=5);
        scene->depth=i==6 ? nil : z;
        for (unsigned y=0;y<192;y++) for (unsigned x=0;x<320;x++) {
            BOOL left=x<130+6*i;
            color[y][x]=left ? 0xff282828 : 0xffc8c8c8;
            depth[y][x]=left ? .25f : .95f;
        }
        MTLRegion r=MTLRegionMake2D(0,0,320,192);
        [image replaceRegion:r mipmapLevel:0 withBytes:color bytesPerRow:1280];
        [z replaceRegion:r mipmapLevel:0 withBytes:depth bytesPerRow:1280];
        [allocator reset];
        [cb beginCommandBufferWithAllocator:allocator];
        [cb useResidencySet:set];
        assert(g3TemporalEncode(t,cb,scene,image,out,1,i/60.,&error));
        const float *params=t->parameters.contents;
        assert(params[64]==(i>=2 && i<=4)); // New history after a gap or 2D transition.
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
        [blit endEncoding];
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
        uint8_t left[4],right[4];
        [pixels getBytes:left bytesPerRow:4 fromRegion:MTLRegionMake2D(width/4,80,1,1) mipmapLevel:0];
        [pixels getBytes:right bytesPerRow:4 fromRegion:MTLRegionMake2D(3*width/4,80,1,1) mipmapLevel:0];
        fprintf(stderr,"temporal %u->%u spatial=%d frame=%u pixels=%d,%d\n",input.width,width,plan.spatial,i,left[0],right[0]);
        assert(abs((int)left[0]-40)<10 && abs((int)right[0]-200)<10);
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
    exercise(device,compiler,lib,G3UpscaleHybrid,480);
    exercise(device,compiler,lib,G3UpscaleHybrid,640);
    exercise(device,compiler,lib,G3UpscaleHybrid,800);
    exercise(device,compiler,lib,G3UpscaleTemporal,800);
}}

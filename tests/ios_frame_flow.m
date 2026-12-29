// SPDX-License-Identifier: GPL-2.0-or-later
#import "FrameFlow.h"
#import "MetalSubmit.h"
#include <assert.h>

// A translating textured surface. The expected midpoint is four pixels
// from either input. Neither replaying a source nor averaging them passes.
enum { W=320,H=192 };
static uint32_t pixels[H][W];
static int image(int x,int y) {
    return 120+50*sin(.22*x)+38*cos(.18*y+.12*x)+28*sin(.15*y-.08*x);
}
// Keep all inputs immutable and all results distinct. Queue the entire
// sequence behind a GPU gate, including multiple wraps of both histories.
static void compare(id<MTLDevice> device,id<MTL4Compiler> compiler,id<MTLLibrary> lib,
                    NSUInteger width,NSUInteger height) {
    const unsigned sequence[]={1,2,3,4,6,7,8,9,10,11,12,13};
    enum { Count=sizeof(sequence)/sizeof(*sequence) };
    NSError *error=nil;
    FgFlow *flows[]={fg_flow_new(device,compiler,lib,width,height,G3RGReference,&error),
                     fg_flow_new(device,compiler,lib,width,height,G3RGStrict,&error)};
    assert(flows[0] && flows[1] && !error);
    assert(flows[0]->history[2] && !flows[1]->history[2] && !flows[1]->pyramid[2][0]);
    assert(flows[0]->layout.top==flows[1]->layout.top);
    uint64_t bytes[2]={0};
    for (int arm=0;arm<2;arm++)
        for (id<MTLAllocation> a in flows[arm]->resident.allAllocations) bytes[arm]+=a.allocatedSize;
    assert(bytes[0]>bytes[1] && bytes[0]-bytes[1]>=width*height*4);
    id<MTLTexture> inputs[Count],outputs[2][Count];
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTLSharedEvent> gate=[device newSharedEvent];
    id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                         width:width height:height mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    NSMutableData *pixels=[NSMutableData dataWithLength:width*height*4],*other=[pixels mutableCopy];
    MTLRegion region=MTLRegionMake2D(0,0,width,height);
    for (unsigned i=0;i<Count;i++) {
        inputs[i]=[device newTextureWithDescriptor:d];
        for (unsigned y=0;y<height;y++) for (unsigned x=0;x<width;x++) {
            unsigned u=x+3*sequence[i],v=y+i;
            ((uint32_t *)pixels.mutableBytes)[y*width+x]=0xff000000u | ((u*37u^v*73u)*0x010307u & 0xffffffu);
        }
        [inputs[i] replaceRegion:region mipmapLevel:0 withBytes:pixels.bytes bytesPerRow:width*4];
        [set addAllocation:inputs[i]];
        if (sequence[i]!=10) for (int arm=0;arm<2;arm++) {
            outputs[arm][i]=[device newTextureWithDescriptor:d];
            [set addAllocation:outputs[arm][i]];
        }
    }
    [set commit];
    dispatch_group_t group=dispatch_group_create();
    [queue waitForEvent:gate value:1];
    unsigned encoders[2]={0},previous=0,matches=0;
    for (unsigned i=0;i<Count;i++) {
        unsigned seq=sequence[i];
        BOOL expected=previous && previous+1==seq && seq!=8 && seq!=10;
        for (unsigned arm=0;arm<2;arm++) {
            FgFlow *flow=flows[arm];
            id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
            id<MTL4CommandBuffer> commands=[device newCommandBuffer];
            [commands beginCommandBufferWithAllocator:allocator];
            [commands useResidencySet:set];
            if (!i) {
                assert(fg_flow_encode(commands,flow,inputs[i],inputs[i],seq,previous,0)<0);
                assert(fg_flow_encode(commands,flow,inputs[i],flow->history[0],seq,previous,0)<0);
                assert(!flow->lastEncoders && !flow->seq[0] && !flow->seq[1]);
            }
            assert(fg_flow_encode(commands,flow,inputs[i],outputs[arm][i],seq,previous,seq==8)==expected);
            [commands endCommandBuffer];
            assert(flow->lastPlan.match==expected && flow->lastPlan.copies==1u+expected);
            if (arm) assert(flow->lastEncoders==1);
            else assert(flow->lastEncoders==(expected ? 13u+flow->layout.top : 6u));
            encoders[arm]+=flow->lastEncoders;
            dispatch_group_enter(group);
            MTL4CommitOptions *options=[MTL4CommitOptions new];
            [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
                (void)allocator; (void)commands; (void)set;
                assert(!feedback.error);
                dispatch_group_leave(group);
            }];
            assert(g3CommitMetal4(queue,&commands,1,options,NO,NULL,nil,nil));
        }
        previous=seq;
    }
    gate.signaledValue=1;
    assert(!dispatch_group_wait(group,dispatch_time(DISPATCH_TIME_NOW,15*NSEC_PER_SEC)));
    for (unsigned i=0;i<Count;i++) {
        if (!i || sequence[i-1]+1!=sequence[i] || sequence[i]==8 || sequence[i]==10) continue;
        [outputs[0][i] getBytes:pixels.mutableBytes bytesPerRow:4*width fromRegion:region mipmapLevel:0];
        [outputs[1][i] getBytes:other.mutableBytes bytesPerRow:4*width fromRegion:region mipmapLevel:0];
        assert([pixels isEqualToData:other]);
        ++matches;
    }
    assert(matches==8);
    fprintf(stderr,"flow paired %lux%lu matches=%u encoders=%u/%u allocations=%llu/%llu\n",
            (unsigned long)width,(unsigned long)height,matches,encoders[0],encoders[1],bytes[0],bytes[1]);
}

int main(void) {
    @autoreleasepool {
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        NSError *error=nil;
        id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
        id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
        id<MTLLibrary> lib=g3FlowLibrary(device,&error);
        assert(lib && compiler && queue && !error);
        @autoreleasepool { compare(device,compiler,lib,64,38); }
        @autoreleasepool { compare(device,compiler,lib,322,194); }
        @autoreleasepool { compare(device,compiler,lib,1280,720); }
        FgFlow *flow=fg_flow_new(device,compiler,lib,W,H,G3RGStrict,&error);
        assert(flow && !error);
        MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:W height:H mipmapped:NO];
        desc.storageMode=MTLStorageModeShared;
        desc.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
        id<MTLTexture> input=[device newTextureWithDescriptor:desc],output=[device newTextureWithDescriptor:desc];
        [flow->resident addAllocation:input];
        [flow->resident addAllocation:output];
        [flow->resident commit];
        int previous=0;
        const int sequence[]={1,2,3,4,6,7,8};
        for (unsigned i=0;i<sizeof sequence/sizeof *sequence;i++) {
            int frame=sequence[i],shift=8*frame;
            for (int y=0;y<H;y++) for (int x=0;x<W;x++)
                pixels[y][x]=0xff000000u | (uint32_t)image(x-shift,y)*0x10101u;
            [input replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:pixels bytesPerRow:W*4];
            id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
            id<MTL4CommandBuffer> commands=[device newCommandBuffer];
            [commands beginCommandBufferWithAllocator:allocator];
            int result=fg_flow_encode(commands,flow,input,output,frame,previous,frame==8);
            assert(result==(previous && previous+1==frame && frame!=8));
            [commands endCommandBuffer];
            dispatch_semaphore_t ready=dispatch_semaphore_create(0);
            MTL4CommitOptions *options=[MTL4CommitOptions new];
            [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
                (void)allocator;
                assert(!feedback.error);
                dispatch_semaphore_signal(ready);
            }];
            assert(g3CommitMetal4(queue,&commands,1,options,NO,NULL,nil,nil));
            assert(!dispatch_semaphore_wait(ready,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC)));
            previous=frame;
            if (!result) continue;
            [output getBytes:pixels bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
            double errorSum=0, sourceError=0, blendError=0;
            for (int y=16;y<H-16;y++) for (int x=16;x<W-16;x++) {
                int mid=image(x-shift+4,y),a=image(x-shift+8,y),b=image(x-shift,y);
                errorSum+=abs((int)(pixels[y][x]&255)-mid);
                sourceError+=abs(b-mid);
                blendError+=abs((a+b)/2-mid);
            }
            fprintf(stderr,"flow %d midpoint MAE %.2f, source %.2f, blend %.2f\n",frame,
                    errorSum/((W-32)*(H-32)),sourceError/((W-32)*(H-32)),blendError/((W-32)*(H-32)));
            assert(errorSum<sourceError && errorSum<blendError);
        }
    }
}

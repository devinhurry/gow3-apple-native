// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise Screen's actual VideoOut encode with offline Play shaders.
#import <Foundation/Foundation.h>
#import "RenderGraphVideo.h"
#import "VideoHelpers.inc"
#include <assert.h>

static float setting;
static float gow3_ios_gamma(void) { return setting; }
enum { G3_FLIP_FAILED=0 };

static BOOL scan(G3VideoGraph *graph,G3RGMode mode,G3Picture *picture,id<MTL4CommandQueue> queue,
                 id<MTLTexture> target,id<MTLTexture> output,id<MTLComputePipelineState> _gamma) {
    NSError *__autoreleasing *error=NULL;
    id<MTLDevice> _device=output.device;
    int index=target ? 0 : -1;
    struct { G3RGMode mode; } _graph={mode};
#define _videoGraph (*graph)
#include "VideoEncode.inc"
#undef _videoGraph
    [commands endCommandBuffer];
    assert(video.op==(!target ? G3VideoBlank : _gamma ? G3VideoGamma : G3VideoBlit));
    assert(!g3VideoPlan(graph,&video,mode,target,output,picture!=NULL,_gamma!=nil,setting));
    id<MTL4CommandBuffer> batch[]={commands};
    MTL4CommitOptions *opt=[MTL4CommitOptions new];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    [opt addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        assert(!feedback.error);
        dispatch_semaphore_signal(done);
    }];
    NSArray *pins=@[commands,allocator,source ?: output,set,(id)args ?: set,(id)exponent ?: set];
    [queue commit:batch count:1 options:opt];
    assert(!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC)));
    assert(pins.count==6);
    g3VideoPublish(graph,&video);
    return YES;
}

int main(int argc,const char **argv) {
  @autoreleasepool {
    assert(argc==2);
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    NSError *error=nil;
    NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];
    id<MTLLibrary> library=[device newLibraryWithURL:url error:&error];
    id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
    MTL4LibraryFunctionDescriptor *fn=[MTL4LibraryFunctionDescriptor new];
    fn.library=library;
    fn.name=@"g3_video_gamma";
    MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];
    desc.computeFunctionDescriptor=fn;
    id<MTLComputePipelineState> gamma=[compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:nil error:&error];
    assert(device && queue && compiler && library && gamma);
    enum { W=13,H=7 };
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                               width:W height:H mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite|MTLTextureUsageRenderTarget|MTLTextureUsagePixelFormatView;
    d.storageMode=MTLStorageModeShared;
    id<MTLTexture> out=[device newTextureWithDescriptor:d];
    id<MTLTexture> reference=[device newTextureWithDescriptor:d];
    G3PresentRing *ring=[G3PresentRing new];
    assert(out && reference && [ring open:device] && [ring resize:d device:device]);
    MTLTextureDescriptor *referenceDescriptor=[d copy];
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsagePixelFormatView;
    d.pixelFormat=MTLPixelFormatBGRA8Unorm_sRGB;
    id<MTLTexture> inputs[]={[device newTextureWithDescriptor:d],[device newTextureWithDescriptor:d]};
    G3VideoPlan invalid={0};
    G3VideoGraph baseline={0};
    assert(!g3VideoPlan(&baseline,&invalid,G3RGMixed,inputs[0],out,NO,NO,0.5f));
    assert(!g3VideoPlan(&baseline,&invalid,G3RGMixed,[out newTextureViewWithPixelFormat:d.pixelFormat],out,NO,YES,1));
    assert(!baseline.pending);
    for (unsigned r=0;r<2;++r) {
        G3VideoGraph graph={0};
        id<MTLResidencySet> first=nil;
        for (unsigned i=0;i<18;++i) @autoreleasepool {
            G3Picture *picture=r ? [ring reserveWrite] : NULL;
            if (picture) out=picture->tex;
            if (!r && i==10) { out=[device newTextureWithDescriptor:referenceDescriptor]; assert(out); }
            uint32_t pattern[W*H],actual[W*H],expected[W*H];
            for (unsigned j=0;j<W*H;j++) pattern[j]=0xff000000u|((i*0x512d3u+j*12345u)&0xffffffu);
            id<MTLTexture> target=i==8 ? nil : inputs[i%2];
            [target replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:pattern bytesPerRow:W*4];
            id<MTLComputePipelineState> p=i==7 ? nil : gamma;
            setting=i%3==0 ? 0.75f : 1;
            assert(scan(&baseline,G3RGObserve,NULL,queue,target,reference,p));
            assert(scan(&graph,G3RGMixed,picture,queue,target,out,p));
            if (r) [ring publishCompletedWithTemporalReset:NO];
            [reference getBytes:expected bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
            [out getBytes:actual bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
            assert(!memcmp(actual,expected,sizeof(actual)));
            if (!p) assert(!memcmp(actual,pattern,sizeof(actual)));
            if (i==1) assert(actual[0]==0xffd31205u);
            G3Picture *slot=picture ?: &graph.single;
            if (!i) first=slot->resident;
            if (i==3) assert(first && first==slot->resident);
            if (!r && i==10) assert(slot->resident!=first);
        }
        assert(graph.published==18 && graph.native==18 && graph.ring==18*r && !graph.pending);
        assert(graph.reusedCommands==(r ? 0 : 17) && graph.reusedSets>0 && graph.counts[G3VideoGamma]==16);
    }
    assert(!baseline.native && baseline.published==36 && !baseline.reusedSets && !baseline.reusedCommands);
    puts("PASS: 36 VideoOut comparisons");
  }
}

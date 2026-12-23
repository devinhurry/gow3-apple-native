// SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>
#import <objc/runtime.h>
#import "MetalReplay.h"
#import "SurfaceMap.h"
#import "TextureUsage.h"
#import "TextureUpgrade.h"
#import "TextureOwnerState.h"
#import "Bootstrap.h"
#import "PassPlanner.h"
#import "OwnerHelpers.inc"

static uintptr_t remap=0x100;
static uint64_t generation=2;
static BOOL failMapping, movingMapping;
static unsigned finishMappingOnRead;
unsigned gow3_ios_slot(uintptr_t address) { (void)address; return 16; }
uint64_t runtime_memory_metal_generation(void) { return generation; }
int runtime_memory_metal_window(uintptr_t address,uint64_t bytes,uint64_t *physical,uint64_t *capacity) {
    if (movingMapping) generation+=2;
    if (finishMappingOnRead && !--finishMappingOnRead) ++generation;
    if (failMapping || !bytes || address<0x1000 || address>0x3000) return -1;
    *physical=address<0x2000 ? remap+address-0x1000 : remap+address-0x2000;
    *capacity=1<<20;
    return 0;
}

#define G3_SURFACE_GET(a) g3SurfaceMapGet(&_surfaceMap,(a))
#define G3_SURFACE_PUT(a,t) g3SurfaceMapPut(&_surfaceMap,(a),(t))
#define G3_SURFACE_REMOVE(a) G3_SURFACE_PUT(a,nil)
#define G3_SURFACE_COUNT (_surfaceMap.n)
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"owner invariant line %d: %s\n",__LINE__,#x); return NO; } } while (0)

@interface OwnerFixture : NSObject {
    id<MTLDevice> _device;
    G3MetalReplay *_replay;
    G3SurfaceMap _surfaceMap;
    G3TextureUsageMode _textureUsageMode;
    BOOL _textureApple5,_textureUsageTrace,_traceFetch,_singleSample,_strictWaits,_pendingDepth;
    uint64_t _textureAllocated,_textureMinimal,_textureReused,_textureUpgrades,_textureUpgradeBytes,_textureUpgradeAliases,_textureUpgradeRejected;
    id<MTLTexture> _targets[16];
    NSMapTable *_resolvedSources;
    NSMutableDictionary<NSNumber *,NSNumber *> *_resolvedEpochs,*_stencilAddresses;
    NSMutableDictionary<NSNumber *,id<MTLTexture>> *_resolved;
    NSMutableSet *_twoSampleSurfaces;
    G3Pass *_pass;
}
- (BOOL)exercise:(id<MTLDevice>)device recording:(BOOL)recording;
@end

@implementation OwnerFixture
- (void)dealloc { g3SurfaceMapDestroy(&_surfaceMap); }
- (BOOL)landClear:(NSError **)error { (void)error; abort(); }
#include "OwnerFinish.inc"
#include "TextureOwnership.inc"

- (BOOL)exercise:(id<MTLDevice>)device recording:(BOOL)recording {
    NSError *error=nil;
    remap=0x100; generation=2; failMapping=movingMapping=NO; finishMappingOnRead=0;
    _device=device;
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    _replay=[[G3MetalReplay alloc] initWithDevice:device queue:queue error:&error];
    CHECK(_replay && (!recording || [_replay enableRecording]));
    g3SurfaceMapReset(&_surfaceMap);
    _textureUsageMode=G3TextureAdaptive;
    _textureApple5=YES;
    _resolved=[NSMutableDictionary new]; _resolvedEpochs=[NSMutableDictionary new];
    _resolvedSources=[NSMapTable strongToWeakObjectsMapTable];
    _twoSampleSurfaces=[NSMutableSet new]; _stencilAddresses=[NSMutableDictionary new];

    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
         width:8 height:8 mipmapped:NO];
    d.storageMode=MTLStorageModePrivate; d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
    id<MTLTexture> old=[device newTextureWithDescriptor:d], replacement=[device newTextureWithDescriptor:d];
    CHECK(old && replacement);
    CHECK([self installAdaptiveSurface:old address:0x1000 bytes:256 upgradeable:YES]);
    _resolved[@0x1000]=old; _resolvedEpochs[@0x1000]=@1; [_resolvedSources setObject:old forKey:@0x1000];
    failMapping=YES;
    CHECK(![self installAdaptiveSurface:replacement address:0x1000 bytes:256 upgradeable:YES]);
    failMapping=NO;
    CHECK(G3_SURFACE_GET(0x1000)==old && _resolved[@0x1000]==old && [_replay valid:@0x1000]);

    // Simulate the guest video thread completing an unrelated MMU map
    // while the cached color allocation has the same full physical backing.
    ++generation; finishMappingOnRead=1;
    CHECK([self validColorSource:old address:0x1000] && !(generation&1));
    ++generation;
    CHECK(![self validColorSource:old address:0x1000]); // permanently odd
    ++generation;
    CHECK([self validColorSource:old address:0x1000]);
    ++generation; finishMappingOnRead=1;
    CHECK([self installAdaptiveSurface:replacement address:0x1700 bytes:256 upgradeable:YES]);
    CHECK([self validColorSource:replacement address:0x1700]);
    G3_SURFACE_REMOVE(0x1700);
    [_replay forget:@0x1700];
    movingMapping=YES; generation+=2;
    CHECK(![self validColorSource:old address:0x1000]);
    CHECK(![self installAdaptiveSurface:replacement address:0x1000 bytes:256 upgradeable:YES]);
    movingMapping=NO;
    CHECK([self validColorSource:old address:0x1000] && G3_SURFACE_GET(0x1000)==old);

    // A stray virtual alias and a differently sized physical subrange are
    // not the full, registered owner. No format upgrade may publish either.
    G3_SURFACE_PUT(0x2000,old);
    CHECK(![self adaptiveUpgradeView:old address:0x1000 format:MTLPixelFormatRGBA8Uint swizzle:NO]);
    CHECK(G3_SURFACE_GET(0x1000)==old && _resolved[@0x1000]==old);
    G3_SURFACE_REMOVE(0x2000);
    CHECK([_replay track:@0x2010 kind:G3TargetRange address:0x2010 bytes:16]);
    G3_SURFACE_PUT(0x2010,old);
    CHECK(![self adaptiveUpgradeView:old address:0x1000 format:MTLPixelFormatRGBA8Uint swizzle:NO]);
    CHECK(G3_SURFACE_GET(0x1000)==old && G3_SURFACE_GET(0x2010)==old);
    G3_SURFACE_REMOVE(0x2010);
    [_replay forget:@0x2010];

    CHECK([_replay begin:&error]);
    [_replay.residency addAllocation:old];
    MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
    pass.colorAttachments[0].texture=old;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    pass.colorAttachments[0].clearColor=MTLClearColorMake(1,0,1,1);
    _pass=[G3Pass new]; _pass.base=old; _pass->colorAddress=0x1000;
    _pass.encoder=[_replay.commands renderCommandEncoderWithDescriptor:pass];
    _pass.objects=[NSMutableArray arrayWithObject:old];
    CHECK(_pass.encoder);
    G3TextureTargetStamp stampBefore={0},stampAfter={0};
    CHECK([_replay textureTargetStamp:&stampBefore address:0x1000]);
    id<MTLTexture> view=[self adaptiveUpgradeView:old address:0x1000 format:MTLPixelFormatRGBA8Uint swizzle:NO];
    if (!view) {
        BOOL live=[_replay textureTargetStamp:&stampAfter address:0x1000];
        fprintf(stderr,"upgrade rejected: pass_open=%d owner_live=%d lastWrite=%llu->%llu\n", _pass!=nil,live,stampBefore.lastWrite,stampAfter.lastWrite);
    }
    CHECK(view && !_pass && G3_SURFACE_GET(0x1000)!=old && !_resolved[@0x1000] && !_resolvedEpochs[@0x1000]);
    id<MTLBuffer> check=[device newBufferWithLength:4096 options:MTLResourceStorageModeShared];
    [_replay.residency addAllocation:check];
    id<MTL4ComputeCommandEncoder> copy=[_replay.commands computeCommandEncoder];
    CHECK(copy);
    [copy barrierAfterQueueStages:MTLStageAll beforeStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
    for (NSUInteger i=0;i<2;++i) {
        id<MTLTexture> source=i ? G3_SURFACE_GET(0x1000) : old;
        [copy copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                   sourceSize:MTLSizeMake(8,8,1) toBuffer:check destinationOffset:i*2048
         destinationBytesPerRow:256 destinationBytesPerImage:2048];
    }
    [copy endEncoding];
    [_replay encoded:@[old,view,check]];
    if (recording) {
        id<MTLSharedEvent> gate=[device newSharedEvent];
        CHECK(gate);
        memset(check.contents,0xa9,4096);
        dispatch_semaphore_t done=dispatch_semaphore_create(0);
        [_replay onCompletion:^BOOL { dispatch_semaphore_signal(done); return YES; }];
        [queue waitForEvent:gate value:1];
        BOOL submitted=[_replay submit:NO error:&error];
        BOOL held=dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,25*NSEC_PER_MSEC))!=0;
        BOOL untouched=((const uint8_t *)check.contents)[0]==0xa9;
        gate.signaledValue=1;
        CHECK(submitted && held && untouched);
        CHECK(dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC))==0);
    } else {
        CHECK([_replay submit:YES error:&error]);
    }
    for (NSUInteger i=0;i<2;++i)
        for (NSUInteger y=0;y<8;++y)
            for (NSUInteger x=0;x<8;++x)
                CHECK(((const uint32_t *)check.contents)[i*512+y*64+x]==UINT32_C(0xffff00ff));

    for (unsigned i=0;i<64;++i) {
        uintptr_t address=0x2200+(i*4);
        NSNumber *key=@(address);
        _resolved[key]=old; _resolvedEpochs[key]=@(i);
        [_resolvedSources setObject:old forKey:key];
        [self invalidateColorResolveAt:address];
        CHECK(!_resolved.count && !_resolvedEpochs.count && !_resolvedSources.count);
    }
    [_replay wrote:0x2000 bytes:16];
    CHECK(![_replay valid:@0x1000]);
    CHECK([self installAdaptiveSurface:replacement address:0x1000 bytes:256 upgradeable:YES]);
    CHECK([_replay begin:&error]);
    __block unsigned labelWrites=0;
    CHECK([_replay afterGPU:^BOOL { ++labelWrites; return YES; } defer:YES reason:G3ReleaseLabel
                        write:0x2000 bytes:8 error:&error]);
    CHECK(![self adaptiveUpgradeView:replacement address:0x1000 format:MTLPixelFormatRGBA8Uint swizzle:NO]);
    CHECK([_replay submit:YES error:&error] && labelWrites==1);
    [_replay wrote:0x2000 bytes:8]; // producer observes published guest label backing write
    CHECK(![_replay valid:@0x1000]);
    CHECK([self surface:&((G3Draw){.address=0x1000,.width=8,.height=8,.color_samples=1})
                    policy:G3SurfaceDiscardStale]);
    id<MTLTexture> mapped=G3_SURFACE_GET(0x1000);
    remap+=0x400; generation+=2;
    CHECK(![self validColorSource:mapped address:0x1000]);
    G3Draw draw={.address=0x1000,.width=8,.height=8,.color_samples=1};
    id<MTLTexture> fresh=[self surface:&draw policy:G3SurfaceDiscardStale];
    CHECK(fresh && fresh!=mapped);
    CHECK([_replay valid:@0x1000]);
    printf("PASS: actual texture owner and in-flight readbacks recording=%d\n",recording);
    return YES;
}
@end

int main(void) {
    @autoreleasepool {
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        if (![device supportsFamily:MTLGPUFamilyMetal4] || ![device supportsFamily:MTLGPUFamilyApple5]) return 77;
        if (![[OwnerFixture new] exercise:device recording:NO]) return 1;
        if (![[OwnerFixture new] exercise:device recording:YES]) return 2;
    }
    return 0;
}

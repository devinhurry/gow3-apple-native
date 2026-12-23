// SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>

typedef struct {
    uint64_t renderHits, computeHits, compiled, saved, renderMisses, computeMisses;
} G3ArchiveCounts;

@interface G3ArchiveEpoch : NSObject
@property(nonatomic,readonly) id<MTL4Compiler> compiler;
@end

@interface G3MetalArchive : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity;
- (id<MTLRenderPipelineState>)render:(MTL4RenderPipelineDescriptor *)descriptor;
- (id<MTLComputePipelineState>)compute:(MTL4ComputePipelineDescriptor *)descriptor;
// A compile joins one epoch from start until its synchronous result returns.
- (G3ArchiveEpoch *)beginCapture;
- (void)finishCapture:(G3ArchiveEpoch *)epoch success:(BOOL)success;
- (void)flush; // asynchronous, including serialization; safe from scene callbacks
- (void)reportAndFlush;
- (void)waitUntilLoaded;
- (void)waitUntilIdle; // tests only; never from a renderer callback
- (G3ArchiveCounts)counts;
@end

// SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>

// The selected shader-cache and its archive child are each opened without
// following links. Caller owns the descriptor (or -1 on failure).
int g3OpenShaderCacheFolder(NSURL *folder, BOOL archive, BOOL create);
BOOL g3WriteCacheData(int folder, NSString *name, NSData *data);

typedef struct {
    uint64_t renderHits, computeHits, compiled, saved, renderMisses, computeMisses;
    uint64_t probes, compacted, evicted, rejected, compactionBuilds;
} G3ArchiveCounts;

@interface G3ArchiveEpoch : NSObject
@property(nonatomic,readonly) id<MTL4Compiler> compiler;
@end

@interface G3MetalArchive : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity;
- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity
              trustedDirectory:(NSURL *)trustedDirectory;
- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity
              trustedDirectory:(NSURL *)trustedDirectory privateMacScope:(BOOL)privateMacScope;
- (id<MTLRenderPipelineState>)render:(MTL4RenderPipelineDescriptor *)descriptor;
- (id<MTLComputePipelineState>)compute:(MTL4ComputePipelineDescriptor *)descriptor;
- (id<MTLRenderPipelineState>)render:(MTL4RenderPipelineDescriptor *)descriptor key:(NSString *)key admit:(BOOL (^)(void))admit;
- (id<MTLComputePipelineState>)compute:(MTL4ComputePipelineDescriptor *)descriptor key:(NSString *)key admit:(BOOL (^)(void))admit;
- (BOOL)containsKey:(NSString *)key;
- (void)noteDemand:(NSString *)key;
- (void)compactWithRecipes:(NSDictionary<NSString *,NSArray *> *)recipes
                descriptor:(id (^)(NSArray *row))decode;
// A compile joins one epoch from start until its synchronous result returns.
- (G3ArchiveEpoch *)beginCapture;
// Startup worker only, before claiming a queued PSO. Never wait on demand.
- (void)allowCaptureTurnover;
// Exact accepted-runtime descriptor work set. It shares the same on-disk
// archive, identity, receipts and total capacity as ordinary PSOs.
- (G3ArchiveEpoch *)beginLiveWorkingCapture;
- (void)finishCapture:(G3ArchiveEpoch *)epoch success:(BOOL)success;
- (void)finishCapture:(G3ArchiveEpoch *)epoch success:(BOOL)success key:(NSString *)key;
- (void)flush; // asynchronous, including serialization; safe from scene callbacks
- (void)reportAndFlush;
- (void)waitUntilLoaded;
// After prior synchronous captures returned: interruptible, bounded wait for
// the normal archive writer to publish its verified snapshot. Does not prove
// individual recipes persisted; callers must look them up again.
- (BOOL)flushPreparationUntil:(dispatch_time_t)deadline;
- (void)waitUntilIdle; // tests only; never from a renderer callback
- (G3ArchiveCounts)counts;
@end

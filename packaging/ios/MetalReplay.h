// SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>
#import "PhysicalIndex.h"
#import "Timeline.h"

// The PM4 worker is the only producer. Metal snapshots argument bindings
// on draw. Referenced memory belongs to a submission until it retires.
typedef struct {
    MTLGPUAddress gpuAddress;
    void *contents;
    NSUInteger length;
} G3Range;

typedef NS_ENUM(unsigned,G3Reason) {
    G3Target,G3Compute,G3Upload,G3Hazard,G3Readback,G3Query,G3Submit,G3Present,
    G3Barrier,G3Capacity,G3PostProcess,G3ReleaseLabel,G3Predicate,G3WaitMemory,G3DmaWait,G3Exposure,G3DispatchReadback,G3Segment,G3LongPass,
    G3PassCount
};

#if TARGET_OS_OSX
void g3ProfileStart(id encoder,char kind,MTL4RenderPassDescriptor *desc);
void g3ProfileProgram(id encoder,const char *op,uint64_t program,unsigned w,unsigned h,unsigned z);
void g3ProfileEnd(id encoder,unsigned draws,char kind);
#else
#define g3ProfileStart(...) ((void)0)
#define g3ProfileProgram(...) ((void)0)
#define g3ProfileEnd(...) ((void)0)
#endif
@interface G3MetalReplay : NSObject
#ifdef G3_IOS_FIRST_BATTLE
- (void)markBattleCalibrationDraw:(BOOL)d2;
#endif
#if TARGET_OS_OSX
// Before begin, only on the main serial PM4 producer.
- (BOOL)enableRecording;
#endif
@property(nonatomic,readonly) id<MTL4CommandBuffer> commands;
@property(nonatomic,readonly) id<MTLResidencySet> residency;
@property(nonatomic,readonly) id<MTL4ArgumentTable> vertex, fragment;
@property(nonatomic,readonly) BOOL shouldSubmit;
@property(nonatomic,copy) void (^onFailure)(NSError *error);
- (instancetype)initWithDevice:(id<MTLDevice>)device queue:(id<MTL4CommandQueue>)queue error:(NSError **)error;
- (BOOL)begin:(NSError **)error;
- (void)encoded:(NSArray *)objects;
- (void)onCompletion:(G3PostAction)action;
- (BOOL)afterGPU:(G3PostAction)action defer:(BOOL)defer reason:(G3Reason)reason error:(NSError **)error;
- (BOOL)submit:(BOOL)wait error:(NSError **)error;
- (BOOL)submit:(BOOL)wait reason:(G3Reason)reason error:(NSError **)error;
- (void)breakPass:(G3Reason)reason draws:(NSUInteger)draws;
- (void)foldedClear;
- (G3Range)allocate:(NSUInteger)bytes;
- (G3Range)guestRange:(uintptr_t)address bytes:(NSUInteger)bytes;
- (BOOL)track:(id)key kind:(unsigned)kind address:(uintptr_t)address bytes:(NSUInteger)bytes;
- (BOOL)valid:(id)key;
#if TARGET_OS_OSX
- (void)advanceFrame;
- (G3Range)zeroVertexRange:(NSUInteger)bytes;
- (id<MTLBuffer>)visibilityBufferFrom:(unsigned *)first;
- (BOOL)consumeVisibility:(unsigned)slots;
- (BOOL)sealVisibility:(NSError **)error;
- (BOOL)waitPredicate:(uintptr_t)address needsSeal:(BOOL *)seal error:(NSError **)error;
- (BOOL)afterGPU:(G3PostAction)action defer:(BOOL)defer reason:(G3Reason)reason
    write:(uintptr_t)address bytes:(NSUInteger)bytes error:(NSError **)error;
- (BOOL)cutAfterEncoder;
- (unsigned)splitThreshold:(unsigned)draws splits:(unsigned)splits;
- (BOOL)mirrorExposure:(id<MTLTexture>)source address:(uintptr_t)address;
#endif
- (id<MTLTexture>)sampled:(NSData *)key;
- (id<MTLTexture>)sampled:(NSData *)key wasTracked:(BOOL *)tracked;
- (BOOL)cacheSampled:(id<MTLTexture>)image key:(NSData *)key address:(uintptr_t)address bytes:(NSUInteger)bytes
           generation:(uint64_t)expected;
- (void)forget:(id)key;
- (void)wrote:(uintptr_t)address bytes:(NSUInteger)bytes;
- (void)wroteRuns:(const uint32_t *)runs count:(size_t)count base:(uintptr_t)base generation:(uint64_t)generation;
- (BOOL)backingCurrent:(uintptr_t)address bytes:(NSUInteger)bytes;
- (BOOL)overlap:(uintptr_t)first with:(uintptr_t)second bytes:(NSUInteger)bytes;
- (BOOL)visibility:(id<MTLBuffer>)slots from:(unsigned)first count:(unsigned)count event:(uintptr_t)address;
- (BOOL)pendingVisibility:(uintptr_t)address;
- (void)profileFrame;
@end

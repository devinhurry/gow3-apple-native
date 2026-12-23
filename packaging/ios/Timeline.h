// SPDX-License-Identifier: GPL-2.0-or-later
// Adapted from nxnative nvn_mtl.m, post_rec and post_complete.
// Copyright (c) 2026 seedds. See third_party/nxnative/LICENSE.
#pragma once
#import <Metal/Metal.h>

#if TARGET_OS_OSX
#include "third_party/nxnative/dm/gfx/nvn/allocator_limits.inc"
enum { G3PostCount = SUB_FLIGHT_MAX };
#else
enum { G3PostCount = 16 };
#endif

// A failed guest write must stop the sequence before any dependent notification.
typedef BOOL (^G3PostAction)(void);

// Each instance belongs to exactly one Metal 4 queue. A GPU shared event
// and a CPU-published fence are deliberately different timelines.
@interface G3Timeline : NSObject
@property(nonatomic,readonly) id<MTLSharedEvent> signal;
@property(nonatomic,readonly) uint64_t done;
@property(nonatomic,readonly) BOOL failed;
- (instancetype)initWithDevice:(id<MTLDevice>)device;
- (BOOL)registerFence:(uint64_t)fence actions:(NSArray<G3PostAction> *)actions;
- (BOOL)appendAction:(G3PostAction)action toFence:(uint64_t)fence;
#if TARGET_OS_OSX
// A successful, ordered terminal notification. Unlike guest actions this
// does not arm an event listener for every ordinary batch.
- (BOOL)registerFence:(uint64_t)fence actions:(NSArray<G3PostAction> *)actions retirement:(dispatch_block_t)retirement;
// Arm at most one GPU-event listener when a fence has guest-visible work.
- (void)notifyOnSignal:(uint64_t)fence;
#endif
- (void)fail:(NSError *)error;
- (void)feedback:(uint64_t)fence error:(NSError *)error;
- (BOOL)early:(uint64_t)fence;
- (BOOL)wait:(uint64_t)fence timeoutMS:(uint64_t)ms error:(NSError **)error;
@end

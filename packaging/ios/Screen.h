// SPDX-License-Identifier: GPL-2.0-or-later
#import <MetalKit/MetalKit.h>
#include "Bootstrap.h"
#include "GameFPS.h"

@interface G3Screen : NSObject <MTKViewDelegate>
@property(nonatomic, readonly) id<MTLDevice> device;
@property(nonatomic, readonly) G3Display display;
@property(nonatomic, copy) void (^presented)(BOOL);
@property(atomic, copy) void (^frameAvailable)(BOOL textured);
#if TARGET_OS_OSX
@property(atomic, copy) NSData *firstFrame;
@property(atomic) unsigned depthChecks;
@property(atomic) unsigned postPasses;
#endif
#if defined(GOW3_IOS_PLAY) && !TARGET_OS_OSX
@property(nonatomic,readonly) G3HUDFrame HUDFrame;
#endif
#if TARGET_OS_IOS
- (void)flushPipelineArchive;
#endif
@property(nonatomic) BOOL showVideo;
// Set before prepare only when the host supports the verified serial copy and
// display-consumer contract. The mobile guest producer watermark is not proven.
@property(nonatomic) BOOL orderedPresentationSink;
// Optional host diagnostics. The core supplies the selected copy sequence;
// the host adds OS screen identity and handles callback arrival separately.
@property(nonatomic,copy) uint64_t (^presentationEnqueued)(uint64_t);
@property(nonatomic,copy) void (^presentationFeedback)(uint64_t,CFTimeInterval);


- (BOOL)prepare:(NSDictionary *)assets error:(NSError **)error;
- (BOOL)render:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable
    completion:(void (^)(NSError *))completion error:(NSError **)error;
@end

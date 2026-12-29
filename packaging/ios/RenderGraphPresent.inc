// SPDX-License-Identifier: GPL-2.0-or-later
#import "RenderGraphTexture.h"

// Presentation is submitted from multiple producers. A ring ticket tracks
// the picture being read, not the lifetime of a drawable or its commands.
@interface G3PresentBatch : NSObject {
@public
    id<MTL4CommandAllocator> allocator;
    id<MTL4CommandBuffer> commands;
    id<MTL4ArgumentTable> table;
    id<MTLResidencySet> resources;
}
@end
@implementation G3PresentBatch
@end

// Only completed work can enter this cache. A fourth simultaneous submission
// has its own storage and never waits for a queue or holds the ring monitor
// waiting for feedback. Rejected submissions and failed batches are discarded.
@interface G3PresentPool : NSObject {
    G3PresentBatch *_idle[3];
    unsigned _count;
}
- (G3PresentBatch *)take;
- (void)recycle:(G3PresentBatch *)batch;
@end
@implementation G3PresentPool
- (G3PresentBatch *)take {
    G3PresentBatch *batch;
    @synchronized(self) {
        if (!_count) return nil;
        batch=_idle[--_count];
        _idle[_count]=nil;
    }
    [batch->allocator reset];
    return batch;
}
- (void)recycle:(G3PresentBatch *)batch {
    // The next submission may read a different generation on another queue.
    [batch->resources removeAllAllocations];
    [batch->resources commit];
    @synchronized(self) {
        if (_count<sizeof(_idle)/sizeof(*_idle)) _idle[_count++]=batch;
    }
}
@end

// A spatial pass writes sampled before the final triangle reads it. Reject
// aliases with the destination, including different views of one allocation.
static BOOL g3RGPresentValid(id<MTLDevice> device,id<MTLTexture> source,id<MTLTexture> sampled,
                             id<MTLTexture> target,BOOL spatial) {
    if (source.device!=device || sampled.device!=device || target.device!=device ||
        source.textureType!=MTLTextureType2D || sampled.textureType!=MTLTextureType2D ||
        target.textureType!=MTLTextureType2D || target.pixelFormat!=MTLPixelFormatBGRA8Unorm ||
        source.sampleCount!=1 || sampled.sampleCount!=1 || target.sampleCount!=1) return NO;
    uint64_t input=g3RGKey(source),output=g3RGKey(target);
    if (input==output) return NO;
    if (!spatial) return sampled==source;
    uint64_t intermediate=g3RGKey(sampled);
    return intermediate!=input && intermediate!=output;
}

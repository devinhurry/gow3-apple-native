// SPDX-License-Identifier: GPL-2.0-or-later
// Mac adaptation of nxnative's DM_PRESENT_QUEUE and present_copy. See
// third_party/nxnative/README.md for the exact MIT-licensed source ranges.
#pragma once
#import <Metal/Metal.h>
#include <stdlib.h>

// One serial VideoOut producer, one AppKit consumer. The display can redraw
// the same picture multiple times, so each read needs a distinct ticket.
typedef struct {
    id<MTLTexture> tex;
    id<MTLBuffer> backing;
    id<MTL4CommandBuffer> cb;
    id<MTL4CommandAllocator> allocator;
    // Only the serial VideoOut copy reads these. The presentation queue
    // samples tex with its own table and residency set.
    id<MTLTexture> view;
    id<MTLBuffer> exponent;
    id<MTL4ArgumentTable> args;
    id<MTLResidencySet> resident;
    uint64_t lastRead;
} G3Picture;

// nxnative present_copy (0c679a9:39329–39345). GNM applies a channel
// swizzle and gamma on the way into the slot, so cache the input view.
// Replace the residency set when the source changes. The previous copy
// has completed before writeOn returns its allocator and arguments.
static inline BOOL g3PictureBindings(G3Picture *slot,id<MTLTexture> view,float gamma,NSError **error) {
    id<MTLDevice> device=slot->tex.device;
    if (!view || !device) return NO;
    if (!slot->args) {
        MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
        layout.maxTextureBindCount=2;
        layout.maxBufferBindCount=1;
        slot->args=[device newArgumentTableWithDescriptor:layout error:error];
    }
    if (!slot->exponent) slot->exponent=[device newBufferWithLength:sizeof(float) options:MTLResourceStorageModeShared];
    if (!slot->args || !slot->exponent.contents) return NO;
    if (view!=slot->view || !slot->resident) {
        id<MTLResidencySet> set=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
        if (!set) return NO;
        [set addAllocation:slot->exponent];
        [set addAllocation:slot->tex];
        [set addAllocation:view.parentTexture ?: view];
        [set commit];
        [slot->args setTexture:view.gpuResourceID atIndex:0];
        [slot->args setTexture:slot->tex.gpuResourceID atIndex:1];
        [slot->args setAddress:slot->exponent.gpuAddress atIndex:0];
        slot->resident=set;
        slot->view=view;
    }
    *(float *)slot->exponent.contents=gamma;
    return YES;
}

// Benchmark-only linear surfaces, following nxnative's buffer-backed texture
// views. Each slot has an independent shared allocation and aligned row pitch.
static BOOL g3BenchmarkPictures(MTLTextureDescriptor *d,id<MTLDevice> device,
                                id<MTLTexture> __strong textures[3],id<MTLBuffer> __strong buffers[3]) {
    if (!d || !device.hasUnifiedMemory || ![device supportsFamily:MTLGPUFamilyApple1] ||
        d.pixelFormat!=MTLPixelFormatBGRA8Unorm || d.storageMode!=MTLStorageModeShared ||
        d.textureType!=MTLTextureType2D || d.sampleCount!=1 || d.mipmapLevelCount!=1 ||
        d.arrayLength!=1 || d.depth!=1 || !d.width || !d.height || d.width>NSUIntegerMax/4) return NO;
    NSUInteger alignment=[device minimumLinearTextureAlignmentForPixelFormat:d.pixelFormat];
    NSUInteger bytes=d.width*4;
    if (!alignment || bytes>NSUIntegerMax-(alignment-1)) return NO;
    NSUInteger row=((bytes+alignment-1)/alignment)*alignment;
    if (row>NSUIntegerMax/d.height || row*d.height>device.maxBufferLength) return NO;
    for (unsigned i=0;i<3;i++) {
        buffers[i]=[device newBufferWithLength:row*d.height options:MTLResourceStorageModeShared];
        if (!buffers[i] || buffers[i].storageMode!=MTLStorageModeShared || !buffers[i].contents) return NO;
        textures[i]=[buffers[i] newTextureWithDescriptor:d offset:0 bytesPerRow:row];
        if (!textures[i] || textures[i].buffer!=buffers[i] || textures[i].bufferOffset!=0 ||
            textures[i].bufferBytesPerRow!=row || textures[i].storageMode!=MTLStorageModeShared) return NO;
    }
    return YES;
}

@interface G3PresentRing : NSObject {
@public
    G3Picture g_pring[3];
    id<MTLSharedEvent> g_pring_ev, g_pres_ev;
    id<MTL4CommandQueue> g_pq4;
    uint64_t picture, read;
    // Keep the last confirmed frame available during VideoOut reconfiguration.
    id<MTLTexture> published;
}
- (BOOL)open:(id<MTLDevice>)device;
- (BOOL)resize:(MTLTextureDescriptor *)descriptor device:(id<MTLDevice>)device;
- (G3Picture *)writeOn:(id<MTL4CommandQueue>)queue;
- (void)publishOn:(id<MTL4CommandQueue>)queue;
- (id<MTLTexture>)current;
- (void)beginRead;
- (void)finishRead;
@end

@implementation G3PresentRing
- (BOOL)open:(id<MTLDevice>)g_dev {
    int g_present_queue_mode __attribute__((unused));
#define FRONT_MAC_PQ_OFF 0
#define MLOG(...) ((void)0)
#define MDIE(...) return NO
#include "third_party/nxnative/dm/gfx/nvn/present_queue.inc"
#undef MDIE
#undef MLOG
#undef FRONT_MAC_PQ_OFF
}
- (BOOL)resize:(MTLTextureDescriptor *)descriptor device:(id<MTLDevice>)device {
    // Old textures are retained by the in-flight display completion closures.
    @synchronized(self) {
        id<MTLTexture> textures[3]={};
        id<MTLBuffer> buffers[3]={};
        BOOL requested=descriptor && getenv("G3_BENCH_NO_AUTO_CAPTURE")!=NULL &&
            !getenv("G3_BENCH_TEXTURE_READBACK");
        BOOL linear=requested && g3BenchmarkPictures(descriptor,device,textures,buffers);
        if (requested) NSLog(@"Mac benchmark VideoOut: %@",linear ? @"shared buffer-backed textures" : @"ordinary texture fallback");
        for (unsigned i=0;i<3;i++) {
            G3Picture *p=&g_pring[i];
            p->tex=linear ? textures[i] : descriptor ? [device newTextureWithDescriptor:descriptor] : nil;
            p->backing=linear ? buffers[i] : nil;
            p->view=nil;
            p->resident=nil;
            if (!descriptor) continue;
            p->tex.label=@"GNM VideoOut copy";
            if (!p->allocator) p->allocator=[device newCommandAllocator];
            if (!p->tex || !p->allocator) return NO;
        }
    }
    return YES;
}
- (G3Picture *)writeOn:(id<MTL4CommandQueue>)queue {
    @synchronized(self) {
        G3Picture *next=&g_pring[(picture+1)%3];
        if (!next->tex) return NULL;
        // VideoOut waits for the previous copy's feedback before returning.
        // The separate display queue may still be sampling that copy.
        [next->allocator reset];
        if (next->lastRead) [queue waitForEvent:g_pres_ev value:next->lastRead];
        return next;
    }
}
- (void)publishOn:(id<MTL4CommandQueue>)queue {
    @synchronized(self) {
        [queue signalEvent:g_pring_ev value:++picture];
        published=g_pring[picture%3].tex;
    }
}
// The caller holds the ring monitor from source selection to finishRead.
// No CPU-side GPU wait or drawable acquisition occurs under that monitor.
- (id<MTLTexture>)current { return published; }
- (void)beginRead { if (picture) [g_pq4 waitForEvent:g_pring_ev value:picture]; }
- (void)finishRead {
    g_pring[picture%3].lastRead=++read;
    [g_pq4 signalEvent:g_pres_ev value:read];
}
@end

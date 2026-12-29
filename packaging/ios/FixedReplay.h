// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#if defined(G3_HOST_EOP_PROBE)
#include <stdint.h>
void g3FixedBegin(uint64_t job, uint64_t bytes);

typedef struct {
    unsigned pixels,first,channels[4],peak;
} G3FixedDiff;

static inline G3FixedDiff g3FixedDiff(const uint32_t *live,const uint32_t *replayed,unsigned count) {
    G3FixedDiff diff={.first=count};
    for (unsigned k=0;k<count;k++) {
        if (live[k]==replayed[k]) continue;
        if (!diff.pixels) diff.first=k;
        ++diff.pixels;
        for (unsigned c=0;c<4;c++) {
            unsigned a=(live[k]>>(8*c))&255,b=(replayed[k]>>(8*c))&255;
            unsigned delta=a>b ? a-b : b-a;
            if (delta) ++diff.channels[c];
            if (diff.peak<delta) diff.peak=delta;
        }
    }
    return diff;
}

#ifdef __OBJC__
#import <Metal/Metal.h>
NSData *g3FixedLibrary(NSURL *url);
BOOL g3FixedActive(void);
BOOL g3FixedCompareDepth(void);
void g3FixedDepthAccess(id<MTL4CommandBuffer> commands,BOOL direct);
void g3FixedDepthPost(id<MTL4CommandBuffer> commands,id<MTLRenderPipelineState> pipeline,
                      id<MTLTexture> source,id<MTLTexture> stencil,id<MTLTexture> plane,id<MTLTexture> mask);
void g3FixedMotionJoin(id<MTL4CommandBuffer> commands,unsigned images);
BOOL g3FixedPostLoad(id<MTL4CommandBuffer> commands,id<MTLTexture> target,unsigned kind);
void g3FixedVariant(id<MTLRenderPipelineState> original,id<MTLRenderPipelineState> grey);
void g3FixedDrawState(BOOL blend,BOOL stencil,const uint32_t *color);
void g3FixedPostColor(id<MTL4CommandBuffer> commands,id<MTLResidencySet> set,unsigned slot,id<MTLTexture> t);
void g3FixedScene(id<MTLTexture> texture);
void g3FixedVideo(id<MTLTexture> target);
void g3FixedCompute(id<MTL4CommandBuffer> commands,NSArray *outputs,void *arguments,size_t length);
#endif
#endif

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#if defined(G3_HOST_EOP_PROBE)
#include <stdint.h>
void g3FixedBegin(uint64_t job, uint64_t bytes);

// RO_C_COPY_TT includes both slices, levels and origins. A partial copy
// cannot be removed by the fixed current-pixel grading comparison.
static inline int g3FixedWholeCopy(const uint64_t a[15],uint64_t w,uint64_t h) {
    return w && h && !(a[2]|a[3]|a[4]|a[5]|a[6]|a[10]|a[11]|a[12]|a[13]|a[14]) &&
           a[7]==w && a[8]==h && a[9]==1;
}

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

// Classify only after a failed comparison. A moving pixel is never
// discounted from the original failure, even if it moves on both arms.
typedef struct {
    unsigned movingA,movingB,stableSplit,stableVsLive,initialMismatch,movingMismatch;
} G3FixedVariation;

static inline G3FixedVariation g3FixedVariation(const uint32_t *live,const uint32_t *failed,
        const uint32_t *a,const uint32_t *b,const uint8_t *moving,unsigned count) {
    G3FixedVariation v={0};
    for (unsigned i=0;i<count;i++) {
        v.movingA+=!!(moving[i]&1);
        v.movingB+=!!(moving[i]&2);
        v.stableSplit+=!moving[i] && a[i]!=b[i];
        v.stableVsLive+=!moving[i] && a[i]==b[i] && live[i]!=a[i];
        if (live[i]!=failed[i]) {
            v.initialMismatch++;
            v.movingMismatch+=!!moving[i];
        }
    }
    return v;
}

#ifdef __OBJC__
#import <Metal/Metal.h>
NSData *g3FixedLibrary(NSURL *url);
NSArray<NSData *> *g3FixedAlphaData(const void *base,NSUInteger length,unsigned samples);
void g3FixedAlphaVariants(id<MTLRenderPipelineState> pipeline,NSArray *variants);
BOOL g3FixedActive(void);
BOOL g3FixedCompareDepth(void);
BOOL g3FixedCompareGrade(void);
BOOL g3FixedCompareComposite(void);
BOOL g3FixedCompareResolve(void);
void g3FixedTile(id<MTL4CommandBuffer> commands,id<MTLTexture> source,id<MTLTexture> output);
void g3FixedCompositeDepth(id<MTL4CommandBuffer> commands,id<MTLTexture> source,id<MTLTexture> plane,BOOL extra);
void g3FixedComposite(id<MTL4CommandBuffer> commands,id<MTLTexture> first,id<MTLTexture> second,
                      id<MTLTexture> plane,id<MTLRenderPipelineState> original,id<MTLRenderPipelineState> direct);
BOOL g3FixedCompareOutput(void);
BOOL g3FixedCompareFills(void);
BOOL g3FixedCompareParticles(void);
void g3FixedParticles(id<MTLTexture> srgb,id<MTLRenderPipelineState> pipeline);
void g3FixedParticleStep(id<MTL4CommandBuffer> commands,BOOL dual);
void g3FixedSplitFill(id<MTLRenderPipelineState> original);
BOOL g3FixedCompareExposure(void);
BOOL g3FixedUsesPostColor(void);
void g3FixedExposure(id<MTL4CommandBuffer> commands,id<MTLComputePipelineState> pipeline,
                     id<MTLTexture> src,id<MTLTexture> blocks,id<MTLTexture> result);
void g3FixedOutput(id<MTL4CommandBuffer> commands,id<MTLTexture> target);
void g3FixedGrade(id<MTL4CommandBuffer> commands,id<MTLTexture> target,id<MTLTexture> copy,
                  id<MTLRenderPipelineState> original,id<MTLRenderPipelineState> fetch);
void g3FixedDepthAccess(id<MTL4CommandBuffer> commands,BOOL direct);
void g3FixedDepthPost(id<MTL4CommandBuffer> commands,id<MTLRenderPipelineState> pipeline,
                      id<MTLTexture> source,id<MTLTexture> stencil,id<MTLTexture> plane,id<MTLTexture> mask);
BOOL g3FixedTracingOrigin(void);
void g3FixedOriginSampler(id<MTLSamplerState> state,MTLSamplerDescriptor *descriptor);
void g3FixedOriginDraw(id<MTL4CommandBuffer> commands,uint64_t vs,uint64_t ps,uint32_t images,
                       uint32_t mips,uint32_t compressed,NSDictionary *samplers);
void g3FixedFoldedClear(id<MTL4CommandBuffer> commands);
void g3FixedProjectionUse(id<MTL4CommandBuffer> commands,id<MTLTexture> depth,id<MTLTexture> color);
void g3FixedProjectionSplit(id<MTL4CommandBuffer> commands,unsigned draws,uint64_t key);
uint64_t g3FixedProjectionKey(void);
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

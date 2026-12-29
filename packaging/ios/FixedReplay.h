// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#if defined(G3_HOST_EOP_PROBE)
#include <stdint.h>
void g3FixedBegin(uint64_t job, uint64_t bytes);
#ifdef __OBJC__
#import <Metal/Metal.h>
NSData *g3FixedLibrary(NSURL *url);
BOOL g3FixedActive(void);
void g3FixedMotionJoin(id<MTL4CommandBuffer> commands,unsigned images);
BOOL g3FixedPostLoad(id<MTL4CommandBuffer> commands,id<MTLTexture> target,unsigned kind);
void g3FixedVariant(id<MTLRenderPipelineState> original,id<MTLRenderPipelineState> grey);
void g3FixedDrawState(BOOL blend,BOOL stencil,const uint32_t *color);
void g3FixedScene(id<MTLTexture> texture);
void g3FixedVideo(id<MTLTexture> target);
void g3FixedCompute(id<MTL4CommandBuffer> commands,NSArray *outputs,void *arguments,size_t length);
#endif
#endif

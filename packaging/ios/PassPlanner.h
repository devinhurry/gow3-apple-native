// SPDX-License-Identifier: GPL-2.0-or-later
// Adapter for the unmodified nxnative pass state and load/store decisions.
#pragma once
#import <Metal/Metal.h>
#include "third_party/nxnative/dm/gfx/nvn/nvn_depth_clear.h"
#include "third_party/nxnative/dm/gfx/nvn/store_state.inc"

typedef struct {
#include "third_party/nxnative/dm/gfx/nvn/pass_clear.inc"
} G3Clear;

static inline G3Clear g3ClearValues(float depth,uint32_t stencil) {
    struct { int depth_mask, stencil_mask; float depth; uint32_t stencil; } clear={1,255,depth,stencil};
    const __typeof__(clear) *c=&clear;
    G3Clear R={0};
#include "third_party/nxnative/dm/gfx/nvn/pass_record.inc"
    return R;
}

// Narrow GNM adaptation of shadPS4 GetEffectiveDepthStencilState
// (vk_depth_stencil_state.h, eccbeae3, Copyright 2026 shadPS4 Emulator
// Project). The fixed-function Z test must be disabled, so stencil zfail
// can never depend on it. Keep both planes for any maintenance, pending
// clear, supported depth bounds or nonstandard depth/color controls.
static inline BOOL g3StencilOnly(uint32_t control,uint32_t render,uint32_t overrideWord,
                                 BOOL boundsSupported,BOOL pending) {
    return (control & 1) && !(control & 0xc0000006u) &&
           (!(control & 8) || !boundsSupported) && !render && !overrideWord && !pending;
}

// nxnative rp_begin / rp_flush: a pending clear belongs to the attachment,
// not the first primitive's scissor. With only a depth/stencil attachment
// and no explicit renderTargetWidth/Height the Metal pass covers the full
// texture. Keep the original restrictions for mixed attachments and any
// sampled inputs that might require the cleared contents first.
static inline BOOL g3CanFoldDepth(id<MTLTexture> pending,id<MTLTexture> depth,
                                  BOOL depthOnly,BOOL samplesImages,
                                  unsigned width,unsigned height) {
    if (!pending || depth!=pending || samplesImages || !width || !height) return NO;
#if TARGET_OS_OSX
    if (depthOnly) return width<=depth.width && height<=depth.height;
#else
    (void)depthOnly;
#endif
    return width==depth.width && height==depth.height;
}

static inline void g3LoadPlanes(MTL4RenderPassDescriptor *pd,id<MTLTexture> t,BOOL depth,BOOL stencil,G3Clear R) {
    MTLPixelFormat pf=t.pixelFormat;
    pd.depthAttachment.texture=t;
#include "third_party/nxnative/dm/gfx/nvn/pass_load.inc"
}

static inline void g3LoadDepth(MTL4RenderPassDescriptor *pd,id<MTLTexture> t,BOOL stencil,G3Clear R) {
    g3LoadPlanes(pd,t,YES,stencil,R);
}

// We can prove the loaded contents dead only when the very next operation
// replaces both planes in full. Otherwise guest aliases may still read them.
static inline void g3EndDepth(id<MTL4RenderCommandEncoder> g_enc,BOOL depth,BOOL stencil,BOOL loaded,BOOL discard) {
    int g_nsd=depth+stencil;
    sd_att planes[]={{.depth=1,.load=loaded,.wrote=!discard},{.depth=2,.load=loaded,.wrote=!discard}};
    sd_att *g_sd=planes+!depth;
#include "third_party/nxnative/dm/gfx/nvn/pass_store.inc"
}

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

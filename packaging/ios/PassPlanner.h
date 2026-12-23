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

static inline void g3LoadDepth(MTL4RenderPassDescriptor *pd,id<MTLTexture> t,BOOL stencil,G3Clear R) {
    BOOL depth=YES;
    MTLPixelFormat pf=t.pixelFormat;
    pd.depthAttachment.texture=t;
#include "third_party/nxnative/dm/gfx/nvn/pass_load.inc"
}

// We can prove the loaded contents dead only when the very next operation
// replaces both planes in full. Otherwise guest aliases may still read them.
static inline void g3EndDepth(id<MTL4RenderCommandEncoder> g_enc,BOOL stencil,BOOL loaded,BOOL discard) {
    int g_nsd=stencil ? 2 : 1;
    sd_att g_sd[]={{.depth=1,.load=loaded,.wrote=!discard},{.depth=2,.load=loaded,.wrote=!discard}};
#include "third_party/nxnative/dm/gfx/nvn/pass_store.inc"
}

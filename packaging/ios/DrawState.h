// SPDX-License-Identifier: GPL-2.0-or-later
// GNM adapter for nxnative at 0c679a9. These globals belong to the one
// serial PM4 ring. The VideoOut queue uses independent tables and encoders.
#pragma once
#import <Metal/Metal.h>
#include "Bootstrap.h"
#include "LiveShader.h"
#include "DrawPsoKey.h"
#include "third_party/nxnative/dm/gfx/nvn/nvn_hmap.h"
#include "third_party/nxnative/dm/gfx/nvn/encoder.inc"

extern uint64_t runtime_memory_metal_generation(void);
static __unsafe_unretained id<MTL4ArgumentTable> g_vt, g_ft;
static uint32_t g_vbuf_dirty;
// PM4 has already been recorded. There are no deferred NVN mesh runs.
static inline void za_check(uint64_t gpu,const char *where,long slot) {
    if (__builtin_expect(!gpu,0)) gow3_ios_post_stop(where);
    (void)slot;
}
#define rec_on() 0
#define rec_table_op(op,t,gpu,i) __builtin_unreachable()
#define geo_mesh_ft_change() ((void)0)
#include "third_party/nxnative/dm/gfx/nvn/argument.inc"
#undef geo_mesh_ft_change
#undef rec_table_op
#undef rec_on

typedef struct {
    MTLResourceID textures[G3StageTextureLimit], samplers[G3StageTextureLimit];
    // batch.objects owns them until encoded; only compare identity in this pass.
    __unsafe_unretained id textureOwners[G3StageTextureLimit], samplerOwners[G3StageTextureLimit];
    uint32_t images, states;
} G3TableShadow;
_Static_assert(G3StageTextureLimit <= 32,"texture and sampler validity masks must fit");
static G3TableShadow g3Tables[2];
static uint64_t g3Generation;
static void g3PrepareDraw(BOOL newEncoder,id<MTL4ArgumentTable> v,id<MTL4ArgumentTable> f,
                          id<MTLRenderPipelineState> pipeline) {
    uint64_t generation=runtime_memory_metal_generation();
    if (newEncoder) {
        g_ed.ok=0;
        g_enc_pso=nil;
        g_enc_dss=nil;
    }
    if (newEncoder || g_vt!=v || g_ft!=f || g_enc_pso!=pipeline ||
        (generation&1) || generation!=g3Generation) {
        g_vt=v;
        g_ft=f;
        g_vt_valid=g_vt_stride_valid=g_ft_valid=g_vbuf_dirty=0;
        g3Tables[0].images=g3Tables[0].states=g3Tables[1].images=g3Tables[1].states=0;
        g3Generation=generation;
    }
}
// Every new pass invalidates these bits before the first bind. A cache
// hit still has the original object and residency in the active flight.
static BOOL g3TableImage(id<MTL4ArgumentTable> table,NSUInteger i,MTLResourceID resource,BOOL sampler,id owner) {
    G3TableShadow *state=&g3Tables[table==g_ft];
    MTLResourceID *last=sampler ? state->samplers : state->textures;
    uint32_t *valid=sampler ? &state->states : &state->images;
    __unsafe_unretained id *owners=sampler ? state->samplerOwners : state->textureOwners;
    uint32_t bit=1u<<i;
    if ((*valid&bit) && !memcmp(&last[i],&resource,sizeof(resource))) {
        if (owners[i]==owner) return NO;
        // Different Objective-C wrapper for the same ID must be retained (and
        // its parent made resident); the table address itself is unchanged.
        owners[i]=owner;
        return YES;
    }
    if (sampler) [table setSamplerState:resource atIndex:i];
    else [table setTexture:resource atIndex:i];
    last[i]=resource;
    owners[i]=owner;
    *valid|=bit;
    return YES;
}

static void g3ApplyDraw(id<MTL4RenderCommandEncoder> en,id<MTLRenderPipelineState> ps,
                        id<MTLDepthStencilState> cur_ds,const G3Draw *draw,const float *vp,BOOL symmetric) {
    const uint32_t *c=draw->context;
    // GCN stencil Replace writes STENCILOPVAL (top byte of 0x10c/0x10d);
    // Metal Replace writes the reference value, which is also the compare
    // operand (STENCILTESTVAL, low byte). When compare is Always the test
    // value is unused, so the reference must carry OPVAL or producers mark
    // the surface with TESTVAL (Gaia first battle: ground marked 0xff, the
    // shadow receiver Greater/ref=95 test then rejects every shadow pixel).
    // Conflict case (compare!=Always + Replace + TESTVAL!=OPVAL) cannot be
    // expressed with one Metal reference: keep TESTVAL and census it.
    // See docs/ios-shadow-stencil-opval-20261226.md.
    uint32_t st_ref[2];
    for (int face=0;face<2;face++) {
        uint32_t word=c[0x10c+face], test=word&255, opval=word>>24;
        unsigned ops=(c[0x10b]>>(face?12:0))&0xfff;
        unsigned compare=(c[0x200]>>(face?20:8))&7;
        BOOL replace=NO;
        for (int i=0;i<3;i++) { unsigned op=(ops>>(4*i))&15; replace|=op>=2&&op<=4; }
        if (replace&&compare==MTLCompareFunctionAlways&&(!face||(c[0x200]&128))) st_ref[face]=opval;
        else {
            st_ref[face]=test;
            if (replace&&test!=opval) {
                static uint64_t census;
                if (!(++census&(census-1)))
                    NSLog(@"stencil-replace-conflict census=%llu face=%d compare=%u test=%u opval=%u",
                          census,face,compare,test,opval);
            }
        }
    }
    struct { uint32_t st_ref[2]; float blend_color[4]; } S={{st_ref[0],st_ref[1]},{}};
    memcpy(S.blend_color,c+0x105,sizeof S.blend_color);
    MTLViewport v={vp[1]-fabs(vp[0]),vp[3]-fabs(vp[2]),2*fabs(vp[0]),2*fabs(vp[2]),
                   vp[5]-(symmetric ? vp[4] : 0),vp[5]+vp[4]};
    unsigned x=c[0xc]&0x7fff,y=(c[0xc]>>16)&0x7fff;
    MTLScissorRect sc={x,y,draw->width-x,draw->height-y};
    int wi=c[0x205]&4 ? MTLWindingClockwise : MTLWindingCounterClockwise;
    int cu=c[0x205]&1 ? MTLCullModeFront : c[0x205]&2 ? MTLCullModeBack : MTLCullModeNone;
    int cl=!(c[0x204]&(3u<<26));
    g_ed_dirty=draw->dirty;
#include "third_party/nxnative/dm/gfx/nvn/apply.inc"
}

static inline void g3DropPipeline(void *value) { CFRelease(value); }

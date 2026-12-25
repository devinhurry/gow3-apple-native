// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
enum {
    G3ShadowWrongVS=1u<<0, G3ShadowWrongPS=1u<<1, G3ShadowWrongDestination=1u<<2,
    G3ShadowWrongCount=1u<<3, G3ShadowWrongColor=1u<<4, G3ShadowWrongDepth=1u<<5,
    G3ShadowWrongStencil=1u<<6, G3ShadowSecondary=1u<<7, G3ShadowWrongMask=1u<<8,
    G3ShadowWrongControl=1u<<9, G3ShadowWrongMin=1u<<10,
};
enum { G3ShadowReceiverIndices=4 };
#define G3_SHADOW_RECEIVER_VS UINT64_C(0x3af97853d381d0b6)
#define G3_SHADOW_RECEIVER_PS UINT64_C(0x3af97853811d0c07)
#define G3_SHADOW_MASK_ADDRESS UINT64_C(0x70bf200000)
#define G3_SHADOW_COLOR_ADDRESS UINT64_C(0x70ba910000)
typedef struct {
    uint64_t vs, ps, destination;
    uint32_t count, mask, control, blend;
    bool color, depth, stencil, secondary;
} G3ShadowReceiverMeta;
static inline bool g3_shadow_receiver_candidate(G3ShadowReceiverMeta p) {
    return p.vs==G3_SHADOW_RECEIVER_VS || p.ps==G3_SHADOW_RECEIVER_PS;
}
static inline unsigned g3_shadow_receiver_reject(G3ShadowReceiverMeta p) {
    return (p.vs!=G3_SHADOW_RECEIVER_VS ? G3ShadowWrongVS : 0) |
        (p.ps!=G3_SHADOW_RECEIVER_PS ? G3ShadowWrongPS : 0) |
        (p.destination!=G3_SHADOW_MASK_ADDRESS ? G3ShadowWrongDestination : 0) |
        (p.count!=G3ShadowReceiverIndices ? G3ShadowWrongCount : 0) |
        (!p.color ? G3ShadowWrongColor : 0) | (!p.depth ? G3ShadowWrongDepth : 0) |
        (!p.stencil ? G3ShadowWrongStencil : 0) | (p.secondary ? G3ShadowSecondary : 0) |
        (p.mask!=1 ? G3ShadowWrongMask : 0) | (p.control!=0x4004b9 ? G3ShadowWrongControl : 0) |
        (p.blend!=0x61410141 ? G3ShadowWrongMin : 0);
}
typedef enum { G3ShadowNotSeen,G3ShadowUnique,G3ShadowAmbiguous } G3ShadowBindingState;
static inline G3ShadowBindingState g3_shadow_binding_state(unsigned matches) {
    return matches==0 ? G3ShadowNotSeen : matches==1 ? G3ShadowUnique : G3ShadowAmbiguous;
}

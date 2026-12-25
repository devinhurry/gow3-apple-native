// SPDX-License-Identifier: GPL-2.0-or-later
#include "ShadowScoutPredicates.h"
#include <assert.h>
int main(void) {
    const G3ShadowReceiverMeta exact={G3_SHADOW_RECEIVER_VS,G3_SHADOW_RECEIVER_PS,G3_SHADOW_MASK_ADDRESS,
        4,1,0x4004b9,0x61410141,true,true,true,false};
    assert(g3_shadow_receiver_candidate(exact));
    assert(!g3_shadow_receiver_reject(exact));
    G3ShadowReceiverMeta bad=exact;
    bad.ps=0;bad.depth=false;bad.stencil=false;bad.secondary=true;bad.destination++;
    assert(g3_shadow_receiver_candidate(bad));
    assert(g3_shadow_receiver_reject(bad)==(G3ShadowWrongPS|G3ShadowWrongDepth|G3ShadowWrongStencil|
        G3ShadowSecondary|G3ShadowWrongDestination));
    bad.vs=0;
    assert(!g3_shadow_receiver_candidate(bad));
    bad=exact;bad.count=6;bad.mask=15;bad.color=false;bad.control=0;bad.blend=0;
    assert(g3_shadow_receiver_reject(bad)==(G3ShadowWrongCount|G3ShadowWrongMask|G3ShadowWrongColor|
        G3ShadowWrongControl|G3ShadowWrongMin));
    assert(g3_shadow_binding_state(0)==G3ShadowNotSeen);
    assert(g3_shadow_binding_state(1)==G3ShadowUnique);
    assert(g3_shadow_binding_state(2)==G3ShadowAmbiguous);
}

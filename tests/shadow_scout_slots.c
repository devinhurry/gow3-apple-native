// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/ShadowScoutSlots.h"
#include <assert.h>
int main(void) {
    const G3ShadowStamp same={0x10,0x20,468,0,16889}, stale={0x10,0x20,468,0,16888};
    assert(g3_shadow_slot_source(4,1,true,false,3,0,4,same,same)==G3SlotOrderedCandidate);
    assert(g3_shadow_slot_source(3,1,false,true,3,5,6,same,same)==G3SlotOrderedCandidate);
    assert(g3_shadow_slot_source(3,1,false,true,3,5,4,same,same)==G3SlotWrongSource);
    assert(g3_shadow_slot_source(3,1,false,true,3,5,6,stale,same)==G3SlotWrongSource);
    assert(g3_shadow_slot_source(4,1,false,true,3,5,6,same,same)==G3SlotWrongSource);
    assert(g3_shadow_slot_source(4,2,true,false,3,0,4,same,same)==G3SlotUnproven);
    assert(g3_shadow_slot_source(3,1,false,true,0,5,6,same,same)==G3SlotUnproven);
    return 0;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "ShadowScoutLineage.h"

typedef enum { G3SlotUnproven, G3SlotWrongSource, G3SlotOrderedCandidate } G3ShadowSlotState;

static inline G3ShadowSlotState g3_shadow_slot_source(unsigned slot,unsigned bindingCount,
        bool direct,bool resolved,unsigned producer,unsigned resolve,unsigned bound,
        G3ShadowStamp source,G3ShadowStamp current) {
    if(bindingCount!=1 || (slot!=3 && slot!=4) || !producer || !bound ||
       !source.mapping || !current.mapping) return G3SlotUnproven;
    if(producer>=bound || !g3_shadow_stamp_equal(source,current)) return G3SlotWrongSource;
    if(slot==4) return direct && !resolved ? G3SlotOrderedCandidate : G3SlotWrongSource;
    if(!resolve) return G3SlotUnproven;
    return !direct && resolved && producer<resolve && resolve<bound ?
        G3SlotOrderedCandidate : G3SlotWrongSource;
}

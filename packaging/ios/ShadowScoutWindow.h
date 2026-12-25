// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
enum { G3ShadowScoutRelative=818, G3ShadowScoutRadius=24, G3ShadowScoutHostCap=4005, G3ShadowScoutObservedHostCap=4500, G3ShadowScoutExtendedHostCap=6200 };
static inline unsigned g3_shadow_scout_center_with_cap(unsigned anchor,unsigned cap) {
    const unsigned finalOffset=G3ShadowScoutRelative+G3ShadowScoutRadius+1;
    if((cap!=G3ShadowScoutHostCap && cap!=G3ShadowScoutObservedHostCap && cap!=G3ShadowScoutExtendedHostCap) || anchor<1900 || anchor>cap-finalOffset) return 0;
    return anchor+G3ShadowScoutRelative;
}
static inline unsigned g3_shadow_scout_center(unsigned anchor) {
    return g3_shadow_scout_center_with_cap(anchor,G3ShadowScoutHostCap);
}
static inline bool g3_shadow_scout_in_window(unsigned output,unsigned center) {
    return center && output>=center-G3ShadowScoutRadius && output<=center+G3ShadowScoutRadius;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
enum { G3ShadowScoutRelative=818, G3ShadowScoutRadius=24, G3ShadowScoutHostCap=4005 };
static inline unsigned g3_shadow_scout_center(unsigned anchor) {
    const unsigned finalOffset=G3ShadowScoutRelative+G3ShadowScoutRadius+1;
    if(anchor<1900 || anchor>G3ShadowScoutHostCap-finalOffset) return 0;
    return anchor+G3ShadowScoutRelative;
}
static inline bool g3_shadow_scout_in_window(unsigned output,unsigned center) {
    return center && output>=center-G3ShadowScoutRadius && output<=center+G3ShadowScoutRadius;
}

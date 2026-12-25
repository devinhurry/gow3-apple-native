// SPDX-License-Identifier: GPL-2.0-or-later
#include "ShadowScoutWindow.h"
#include <assert.h>
#include <limits.h>
int main(void) {
    assert(!g3_shadow_scout_center_with_cap(3500,4005));
    assert(g3_shadow_scout_center_with_cap(3500,4500)==4318);
    assert(!g3_shadow_scout_center_with_cap(3500,4501));
    assert(g3_shadow_scout_center_with_cap(5200,6200)==6018);
    assert(!g3_shadow_scout_center_with_cap(5400,6200));


    assert(g3_shadow_scout_center(0)==0);
    assert(g3_shadow_scout_center(1899)==0);
    assert(g3_shadow_scout_center(UINT_MAX)==0);
    assert(g3_shadow_scout_center(3131)==3949);
    assert(g3_shadow_scout_center(3162)==3980);
    assert(g3_shadow_scout_center(3163)==0);
    assert(!g3_shadow_scout_in_window(3920,3949));
    assert(!g3_shadow_scout_in_window(3924,3949));
    assert(g3_shadow_scout_in_window(3925,3949));
    assert(g3_shadow_scout_in_window(3973,3949));
    assert(!g3_shadow_scout_in_window(3974,3949));
    assert(!g3_shadow_scout_in_window(0,0));
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/TouchStick.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    assert(g3_touch_lane(12,800,false,false,false)==G3TouchLeft);
    assert(g3_touch_lane(400,800,false,true,false)==G3TouchRight);
    assert(g3_touch_lane(750,800,true,true,true)==G3TouchButton);
    assert(g3_touch_lane(750,800,false,true,true)==G3TouchIgnored);
    assert(g3_touch_lane(-1,800,false,false,false)==G3TouchIgnored);
    G3StickPoint left={5,150}, right={795,150};
    G3StickPoint out=g3_touch_stick(&left,left,61.6,false);
    assert(g3_touch_axis(out.x)==128 && g3_touch_axis(out.y)==128);
    out=g3_touch_stick(&left,(G3StickPoint){5,154},61.6,false);
    assert(out.y==0);
    out=g3_touch_stick(&left,(G3StickPoint){5,150+61.6*.20},61.6,false);
    assert(fabs(out.y-pow(.13/.64,.30))<1e-12);
    out=g3_touch_stick(&left,(G3StickPoint){-65,150},61.6,false);
    assert(out.x==-1 && left.x==5 && g3_touch_axis(out.x)==0);
    out=g3_touch_stick(&right,(G3StickPoint){795,70},60,true);
    assert(out.y==-1 && right.y==130 && g3_touch_axis(out.y)==0);
    out=g3_touch_stick(&right,(G3StickPoint){795,175},60,true);
    assert(out.y>.9 && out.y<1);
    out=g3_touch_stick(&right,(G3StickPoint){795,220},60,true);
    assert(out.y==1 && right.y==160 && g3_touch_axis(out.y)==255);
    out=g3_touch_stick(&right,(G3StickPoint){825,190},60,true);
    assert(out.x>0 && out.y>0 && fabs(out.x-out.y)<1e-12);
    puts("GOW3 floating stick math/routing: passed");
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/TouchStick.h"
#include "../packaging/ios/PadSwipe.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    assert(g3_touch_lane(12,800,false,false,false)==G3TouchLeft);
    assert(g3_touch_lane(400,800,false,true,false)==G3TouchRight);
    assert(g3_touch_lane(750,800,true,true,true)==G3TouchButton);
    assert(g3_touch_lane(750,800,false,true,true)==G3TouchIgnored);
    assert(g3_touch_lane(-1,800,false,false,false)==G3TouchIgnored);
    G3StickTravel movement=g3_touch_travel(false,true,1);
    G3StickTravel tablet=g3_touch_travel(true,false,1);
    assert(movement.radius==61.6 && g3_touch_travel(false,false,1).radius==61.6);
    assert(tablet.radius==60 && tablet.full==48 && tablet.dead==6);
    G3StickPoint left={5,150}, right={795,150};
    G3StickPoint out=g3_touch_stick(&left,left,movement);
    assert(g3_touch_axis(out.x)==128 && g3_touch_axis(out.y)==128);
    out=g3_touch_stick(&left,(G3StickPoint){5,154},movement);
    assert(out.y==0);
    out=g3_touch_stick(&left,(G3StickPoint){5,150+61.6*.20},movement);
    assert(fabs(out.y-pow(.13/.64,.30))<1e-12);
    out=g3_touch_stick(&left,(G3StickPoint){-65,150},movement);
    assert(out.x==-1 && left.x==5 && g3_touch_axis(out.x)==0);
    out=g3_touch_stick(&right,(G3StickPoint){795,70},tablet);
    assert(out.y==-1 && right.y==130 && g3_touch_axis(out.y)==0);
    out=g3_touch_stick(&right,(G3StickPoint){795,175},tablet);
    assert(out.y>.9 && out.y<1);
    out=g3_touch_stick(&right,(G3StickPoint){795,220},tablet);
    assert(out.y==1 && right.y==160 && g3_touch_axis(out.y)==255);
    out=g3_touch_stick(&right,(G3StickPoint){825,190},tablet);
    assert(out.x>0 && out.y>0 && fabs(out.x-out.y)<1e-12);
    G3StickPoint phone={600,100};
    G3StickTravel swipe=g3_touch_travel(true,true,1);
    out=g3_touch_stick(&phone,(G3StickPoint){604,100},swipe);
    assert(out.x==0 && g3_touch_short_tap(.15,4,swipe.dead));
    out=g3_touch_stick(&phone,(G3StickPoint){605,100},swipe);
    assert(out.x>0 && !g3_touch_short_tap(.15,5,swipe.dead));
    out=g3_touch_stick(&phone,(G3StickPoint){608,100},swipe);
    assert(fabs(out.x-.5)<1e-12);
    out=g3_touch_stick(&phone,(G3StickPoint){612,100},swipe);
    assert(out.x==1 && g3_touch_axis(out.x)==255 && phone.x==600);
    out=g3_touch_stick(&phone,(G3StickPoint){660,100},swipe);
    assert(out.x==1 && phone.x==645);
    out=g3_touch_stick(&phone,(G3StickPoint){633,100},swipe);
    assert(out.x==-1 && g3_touch_axis(out.x)==0);
    G3StickPoint origin={0,0};
    out=g3_touch_stick(&origin,(G3StickPoint){9,12},g3_touch_travel(true,true,1.24));
    assert(fabs(out.x-.6)<1e-12 && fabs(out.y-.8)<1e-12);
    assert(!g3_touch_flick(origin,(G3StickPoint){60,0},movement,.02,&out));
    assert(!g3_touch_flick(origin,(G3StickPoint){60,0},tablet,.02,&out));
    assert(!g3_touch_flick(origin,(G3StickPoint){5.99,0},swipe,.01,&out));
    assert(g3_touch_flick(origin,(G3StickPoint){-6,0},swipe,.100,&out) && out.x==-1);
    assert(!g3_touch_flick(origin,(G3StickPoint){6,0},swipe,.101,&out));
    assert(g3_touch_flick(origin,(G3StickPoint){0,12},swipe,.3,&out) && out.y==1);
    assert(g3_touch_flick(origin,(G3StickPoint){6,-8},g3_touch_travel(true,true,1.24),.05,&out));
    assert(fabs(out.x-.6)<1e-12 && fabs(out.y+.8)<1e-12);
    G3PadSwipe flick={.startedMS=UINT32_MAX-19,.active=true};
    assert(g3_pad_swipe_live(flick,99) && !g3_pad_swipe_live(flick,100));
    flick.seen=true;
    assert(g3_pad_swipe_live(flick,29) && !g3_pad_swipe_live(flick,30));
    assert(g3_touch_near_button(96,26) && !g3_touch_near_button(96.01,26));
    assert(g3_touch_short_tap(.35,4.2,4.3));
    assert(!g3_touch_short_tap(.351,0,4.3));
    assert(!g3_touch_short_tap(.15,4.4,4.3));
    assert(g3_touch_double(.2,48,1));
    assert(!g3_touch_double(.201,0,1) && !g3_touch_double(.10,48.01,1));
    puts("GOW3 floating stick and tap guards: passed");
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct { double x, y; } G3StickPoint;
enum { G3TouchIgnored=-2, G3TouchButton=-1, G3TouchLeft=0, G3TouchRight=1 };

static inline int g3_touch_lane(double x, double width, bool button,
                                bool leftOccupied, bool rightOccupied) {
    if (button) return G3TouchButton;
    if (!(x>=0 && x<width)) return G3TouchIgnored;
    if (x<width*0.5) return leftOccupied ? G3TouchIgnored : G3TouchLeft;
    return rightOccupied ? G3TouchIgnored : G3TouchRight;
}

typedef struct {
    double dead, full, radius;
    bool right;
    double flick;
} G3StickTravel;

static inline G3StickTravel g3_touch_travel(bool right, bool phone, double scale) {
    // Only the phone's floating right stick needs the short dodge gesture.
    if (right && phone) return (G3StickTravel){4*scale,12*scale,15*scale,true,6*scale};
    if (right) return (G3StickTravel){6*scale,48*scale,60*scale,true,0};
    double radius=61.6*scale;
    return (G3StickTravel){.07*radius,.71*radius,radius,false,0};
}

// A quick stroke gets full tilt before the normal analog ramp finishes.
// A slower drag must reach normal full tilt to qualify for release protection.
static inline bool g3_touch_flick(G3StickPoint origin, G3StickPoint touch,
                                  G3StickTravel travel, double elapsed, G3StickPoint *direction) {
    if (!travel.flick || elapsed<0) return false;
    double dx=touch.x-origin.x, dy=touch.y-origin.y, d=hypot(dx,dy);
    if (d<(elapsed<=.100 ? travel.flick : travel.full)) return false;
    *direction=(G3StickPoint){dx/d,dy/d};
    return true;
}

// TouchNX v2.1.5-totk response curves and floating right anchor.
static inline G3StickPoint g3_touch_stick(G3StickPoint *anchor, G3StickPoint touch,
                                         G3StickTravel travel) {
    double dx=touch.x-anchor->x, dy=touch.y-anchor->y;
    double d=hypot(dx,dy);
    if (travel.radius<=0 || d<=travel.dead) return (G3StickPoint){0,0};
    if (travel.right && d>travel.radius) {
        anchor->x=touch.x-dx*travel.radius/d;
        anchor->y=touch.y-dy*travel.radius/d;
    }
    double strength=fmin((d-travel.dead)/(travel.full-travel.dead),1);
    if (!travel.right) strength=pow(strength,.30);
    return (G3StickPoint){dx/d*strength,dy/d*strength};
}

static inline uint8_t g3_touch_axis(double axis) {
    // Orbis raw Y increases down; 0/128/255 are the two extremes and center.
    return (uint8_t)lrint(128+axis*(axis<0 ? 128 : 127));
}

// TouchNX v2.1.5-totk bounds; the right-side 70 pt margin is measured
// from the actual button edge for GOW3, as requested.
static inline bool g3_touch_near_button(double centerDistance, double radius) {
    return centerDistance<=radius+70;
}
static inline bool g3_touch_short_tap(double duration, double drift, double maxDrift) {
    return duration>=0 && duration<=.35 && drift<=maxDrift;
}
static inline bool g3_touch_double(double gap, double distance, double scale) {
    return gap>=0 && gap<=.20 && distance<=48*scale;
}

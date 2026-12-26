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

// At unit scale the floating right stick reaches full tilt after 32 pt
// on phones and 48 pt on tablets. The left stick keeps its original travel.
static inline double g3_touch_radius(bool right, bool phone) {
    if (!right) return 61.6;
    return phone ? 40 : 60;
}

static inline double g3_touch_dead_fraction(bool right) {
    return right ? .10 : .07;
}

// TouchNX v2.1.5-totk response curves and floating right anchor.
static inline G3StickPoint g3_touch_stick(G3StickPoint *anchor, G3StickPoint touch,
                                         double radius, bool right) {
    double dx=touch.x-anchor->x, dy=touch.y-anchor->y;
    double d=hypot(dx,dy);
    if (radius<=0) return (G3StickPoint){0,0};
    if (right && d>radius) {
        anchor->x=touch.x-dx*radius/d;
        anchor->y=touch.y-dy*radius/d;
    }
    double dead=g3_touch_dead_fraction(right), full=right ? .80 : .71;
    if (d<=radius*dead) return (G3StickPoint){0,0};
    double strength=pow(fmin((d/radius-dead)/(full-dead),1),right ? 1 : .30);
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

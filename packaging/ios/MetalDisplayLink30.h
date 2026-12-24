// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

// One pending retained invalidation, at most two actual terminal GPU
// submissions owned by the presenter across link/resize/scene transitions.
enum { G3Link30MaxInFlight = 2 };
typedef struct {
    uint64_t picture;
    bool retained;
    double lastTarget;
} G3Link30Phase;
static inline bool g3Link30Pending(G3Link30Phase state,uint64_t picture) {
    return picture && (state.retained || picture!=state.picture);
}
static inline bool g3Link30Due(G3Link30Phase state,double target) {
    if (!isfinite(target) || target<=0) return false;
    // Request 30 Hz from CoreAnimation; its fallback/mismatched physical
    // refresh may have faster callbacks. Follow target display time and
    // allow 2 ms of boundary tolerance (as NXNative), never burst to catch up.
    return state.lastTarget<=0 || target-state.lastTarget>=1.0/30.0-.002;
}
static inline void g3Link30Admit(G3Link30Phase *state,uint64_t picture,double target) {
    state->picture=picture; state->retained=false; state->lastTarget=target;
}
static inline void g3Link30Invalidate(G3Link30Phase *state) { state->retained=true; }

// Diagnostics only: request cadence and real presented cadence are separate.
typedef struct { double first,last,maxGap; unsigned count; } G3Link30Targets;
static inline bool g3Link30TargetNote(G3Link30Targets *w,double target) {
    if (!isfinite(target) || target<=0 || target<=w->last) return false;
    if (!w->count) w->first=target;
    else if (target-w->last>w->maxGap) w->maxGap=target-w->last;
    w->last=target;
    return ++w->count==120;
}

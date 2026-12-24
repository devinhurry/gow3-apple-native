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
    double lastTarget,nextTarget,lastCallback,callbackInterval;
} G3Link30Phase;
static inline bool g3Link30Pending(G3Link30Phase state,uint64_t picture) {
    return picture && (state.retained || picture!=state.picture);
}
// Observe callbacks even when there is no new picture. A callback that was
// missed must not stretch the nearest-tick window to cover multiple ticks.
static inline bool g3Link30Observe(G3Link30Phase *state,double target,double interval) {
    if (!isfinite(target) || target<=0 || target<=state->lastCallback) return false;
    if (isfinite(interval) && interval>0 && interval<=1.0/30.0)
        state->callbackInterval=interval;
    else if (state->lastCallback>0 && target-state->lastCallback<=1.0/30.0+.002)
        state->callbackInterval=fmin(target-state->lastCallback,1.0/30.0);
    state->lastCallback=target;
    return true;
}
static inline bool g3Link30Due(G3Link30Phase state,double target) {
    if (!isfinite(target) || target<=0 || target<=state.lastTarget) return false;
    // Use the nearest physical tick to the independent 30Hz phase; on
    // non-multiple rates the gaps alternate rather than locking to a divisor.
    return state.nextTarget<=0 || target+.5*state.callbackInterval>=state.nextTarget;
}
static inline void g3Link30Admit(G3Link30Phase *state,uint64_t picture,double target) {
    const double period=1.0/30.0;
    state->picture=picture; state->retained=false; state->lastTarget=target;
    // Do not accumulate debt during a stalled display or an idle guest.
    // For a short missed tick, skip elapsed slots rather than issuing a burst.
    if (state->nextTarget<=0 || target-state->nextTarget>2*period)
        state->nextTarget=target+period;
    else {
        state->nextTarget+=period;
        if (state->nextTarget<=target+.5*state->callbackInterval)
            state->nextTarget+=period;
    }
    if (state->nextTarget<=target+.5*state->callbackInterval)
        state->nextTarget=target+period;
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

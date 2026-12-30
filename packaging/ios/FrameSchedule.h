// SPDX-License-Identifier: MIT
// Explicit-rate policy and midpoint clock from nxnative nvn_fg.inc.
#pragma once
#include <math.h>
#include <string.h>

enum { FG_TICK_EMPTY, FG_TICK_ORIGINAL, FG_TICK_GENERATED };
typedef struct {
    double last, intervals[8], fps, stable_since;
    int samples, have_last, target, mode, stable;
} G3FGCadence;

static inline int fg_screen_rate(int hz) { return hz >= 114 ? 120 : hz == 80 ? 80 : hz >= 57 ? 60 : hz > 0 ? hz : 0; }
static inline void fg_observe(G3FGCadence *state,double now, int screen_rate, unsigned source_limit) {
    if (isfinite(now)) {
        if (state->have_last) {
            double dt = now - state->last; state->last = now;
            if (isfinite(dt) && dt > 0) {
                if (state->samples == 8) { memmove(state->intervals, state->intervals + 1, 7 * sizeof(double)); state->samples--; }
                state->intervals[state->samples++] = fmin(1. / 15, fmax(1. / 120, dt));
                if (state->samples >= 4 && !(state->samples & 1)) {
                    double sorted[8]; memcpy(sorted, state->intervals, state->samples * sizeof(double));
                    for (int i = 1; i < state->samples; i++) { double v = sorted[i]; int j = i; while (j && sorted[j - 1] > v) { sorted[j] = sorted[j - 1]; j--; } sorted[j] = v; }
                    int cut = state->samples / 4; double sum = 0; for (int i = cut; i < state->samples - cut; i++) sum += sorted[i];
                    state->fps = (state->samples - 2 * cut) / sum;
                }
            } else state->samples = 0;
        } else { state->have_last = 1; state->last = now; }
    }
    if (source_limit > 0) {
        // Explicit targets keep the display cadence through short bursts in the source.
        if (source_limit == 24) state->target = 48;
        else if (source_limit == 40 && screen_rate >= 80) state->target = 80;
        else state->target = source_limit > 30 && screen_rate == 120 ? 120 : 60;
    }
    int can_interpolate = screen_rate>=60 || (state->target == 48 && screen_rate > 0);
    state->mode = state->samples < 8 || !(state->fps > 0) ? 0 : state->fps >= state->target - fmax(1., state->target * .05) ? 1 : can_interpolate ? 3 : 2;
}
static inline int fg_frame_for_update(double target, double refresh, double original_at, double midpoint,
                               int original_ready, int generated_ready) {
    if (!original_ready) return FG_TICK_EMPTY;
    // Round both targets against the same refresh clock, with the original taking priority.
    // A midpoint can land exactly between two ticks (24 fps at 120 Hz).
    // Resolve ties consistently despite rounding of absolute timestamps.
    double boundary = target + refresh / 2 + 1e-9;
    if (boundary >= original_at) return FG_TICK_ORIGINAL;
    if (generated_ready && boundary >= midpoint && boundary < midpoint + refresh)
        return FG_TICK_GENERATED;
    return FG_TICK_EMPTY;
}

// In a 60-on-60 session a fixed 1/60 source interval leaves no midpoint
// even when the game actually delivers 35–45 frames per second. Quantize
// publication time on the display link's clock, not the requested cap.
typedef struct { double target, lead; } G3FGLinkClock;
typedef struct { double original; int midpoint; } G3FGLinkPlan;

static inline void g3FGLinkObserve(G3FGLinkClock *clock,double target,double received,double refresh) {
    if (!isfinite(target) || !isfinite(received) || !(target>received) || !(received>0) ||
        !(refresh>0) || !isfinite(refresh) || target<=clock->target) return;
    // Allow one display update for the new endpoint to arrive before its
    // original is due. Keep a fixed offset so callback jitter cannot drift it.
    if (!clock->target || target-clock->target>4*refresh)
        clock->lead=fmin(target-received,3*refresh)+1.25*refresh;
    clock->target=target;
}

static inline G3FGLinkPlan g3FGLinkPlan(G3FGLinkClock clock,double refresh,double published,
                                       double previous,double lastOriginal,int held) {
    if (!(clock.target>0) || !(clock.lead>0) || !(refresh>0) ||
        !(published>0) || !isfinite(published)) return (G3FGLinkPlan){0};
    double tick=round((published+clock.lead-clock.target)/refresh);
    double original=clock.target+tick*refresh;
    double prior=round((previous+clock.lead-clock.target)/refresh);
    // An update currently held by the worker can still display the midpoint.
    // Otherwise only a future update is available. Never postpone an original
    // while waiting for flow completion.
    int midpoint=previous>0 && published>previous && tick-prior>=2 &&
                 tick>=(held ? 1 : 2) && original-lastOriginal>1.5*refresh;
    return (G3FGLinkPlan){original,midpoint};
}

static inline double g3PairTime(double ideal, int target, double seed, double refresh) {
    if (target == 48 || target == 80) return ideal - .5 / target;
    if (seed > 0) ideal = seed + round((ideal - seed) / refresh) * refresh;
    return ideal - refresh / 2;
}

// A late temporal reset has no midpoint to display before its new original.
// Resume after one output step, never less than a display refresh or more
// than the normal source interval. Check the deadline after phase rounding.
static inline double g3PairRestart(double now,double interval,int target,double seed,double refresh) {
    double first=now+fmin(interval,fmax(interval*.5,refresh));
    return g3PairTime(first,target,seed,refresh)>now ? first : now+interval;
}

// Rebuilding temporal history can outlast the old presentation deadline.
// Keep a valid cadence, but don't submit the new seed with a stale timestamp.
static inline int g3PairSeedExpired(double ideal,int target,double seed,double refresh,double now) {
    return g3PairTime(ideal,target,seed,refresh)<=now;
}

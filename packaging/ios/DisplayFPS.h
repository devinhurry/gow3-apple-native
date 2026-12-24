// SPDX-License-Identifier: GPL-2.0-or-later
// Bounded history of actual display timestamps (host seconds).
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { G3DisplayHistory=128 };
typedef struct { uint64_t epoch, number; } G3DisplayTicket;
typedef struct { uint64_t number; double shown; } G3DisplaySample;
typedef struct {
    bool enabled;
    uint64_t epoch, issued, drawableSize;
    double drawableShown;
    G3DisplaySample history[G3DisplayHistory];
} G3DisplayFPS;

static inline void g3DisplayFPSReset(G3DisplayFPS *state,bool enabled) {
    state->enabled=enabled;
    ++state->epoch;
    state->issued=0;
    state->drawableSize=0;
    state->drawableShown=0;
    memset(state->history,0,sizeof state->history);
}
static inline G3DisplayTicket g3DisplayFPSIssue(G3DisplayFPS *state) {
    if(!state->enabled) return (G3DisplayTicket){0};
    return (G3DisplayTicket){state->epoch,++state->issued};
}
static inline bool g3DisplayFPSRecord(G3DisplayFPS *state,G3DisplayTicket ticket,double shown) {
    if(!state->enabled || ticket.epoch!=state->epoch || !ticket.number ||
       ticket.number>state->issued || state->issued-ticket.number>=G3DisplayHistory ||
       !isfinite(shown) || shown<=0) return false;
    G3DisplaySample *sample=&state->history[ticket.number%G3DisplayHistory];
    if(sample->number==ticket.number) return false;
    // Two notifications for the same display instant are one visible update.
    for(unsigned i=0;i<G3DisplayHistory;++i)
        if(state->history[i].shown==shown) return false;
    *sample=(G3DisplaySample){ticket.number,shown};
    return true;
}
static inline bool g3DisplayFPSRecordDrawable(G3DisplayFPS *state,G3DisplayTicket ticket,double shown,uint64_t size) {
    if (!g3DisplayFPSRecord(state,ticket,shown)) return false;
    if (size && shown>=state->drawableShown) {
        state->drawableSize=size;
        state->drawableShown=shown;
    }
    return true;
}
static inline double g3DisplayFPSRate(const G3DisplayFPS *state,double now) {
    if(!state->enabled || !isfinite(now)) return -1;
    double first=now,last=0; unsigned count=0;
    for(unsigned i=0;i<G3DisplayHistory;++i) {
        double shown=state->history[i].shown;
        if(shown<=0 || now-shown>1.0 || shown>now) continue;
        if(shown<first) first=shown;
        if(shown>last) last=shown;
        ++count;
    }
    // No fake cap rate or stale 30 after the stream stops. A fresh pair
    // alone is also not a useful average; wait for a quarter-second span.
    return count>1 && last-first>=.24 && now-last<=.25 ? (count-1)/(last-first) : -1;
}

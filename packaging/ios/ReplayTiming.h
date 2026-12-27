// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// One game queue, one 60-output reporting window. Feedback can arrive out
// of order and commit times can overlap. Keep the disjoint intervals, not
// an inferred idle time from subtracting summed durations from wall time.
enum { G3ReplaySpanLimit=1024 };
typedef struct { double start,end; bool query; } G3ReplaySpan;
typedef struct {
    uint64_t totalNS;
    double covered,gaps,longestGap,afterQuery;
    unsigned samples,invalid,overflow;
} G3ReplayStats;
typedef struct {
    G3ReplayStats stats;
    unsigned count;
    G3ReplaySpan spans[G3ReplaySpanLimit];
} G3ReplayTiming;

// Usually appends or extends the last interval. If the bounded list fills,
// retain the full duration sum and mark coverage unavailable for this window.
static inline void g3ReplayInterval(G3ReplayTiming *t,double start,double end,bool query) {
    if (!(start>0 && end>=start && isfinite(end))) { ++t->stats.invalid; return; }
    t->stats.totalNS+=(uint64_t)((end-start)*1e9);
    ++t->stats.samples;
    if (t->stats.overflow || start==end) return;
    unsigned last=t->count;
    while (last && t->spans[last-1].start>end) --last;
    unsigned first=last;
    while (first && t->spans[first-1].end>=start) --first;
    if (first<last) {
        if (start>t->spans[first].start) start=t->spans[first].start;
        // Attribute a following gap to the right edge of the union, not
        // to whichever command buffer happened to call back last.
        G3ReplaySpan right=t->spans[last-1];
        if (end<right.end) { end=right.end; query=right.query; }
        else if (end==right.end) query=query && right.query;
    } else if (t->count==G3ReplaySpanLimit) {
        t->stats.overflow=1;
        return;
    }
    if (last<t->count && last!=first+1)
        memmove(t->spans+first+1,t->spans+last,(t->count-last)*sizeof(*t->spans));
    t->spans[first]=(G3ReplaySpan){start,end,query};
    t->count=first+1+(t->count-last);
}

static inline G3ReplayStats g3TakeReplayTiming(G3ReplayTiming *t) {
    G3ReplayStats result=t->stats;
    if (!t->count || result.invalid || result.overflow) {
        result.covered=result.gaps=result.longestGap=result.afterQuery=-1;
    } else for (unsigned i=0;i<t->count;++i) {
        result.covered+=t->spans[i].end-t->spans[i].start;
        if (i) {
            double gap=t->spans[i].start-t->spans[i-1].end;
            result.gaps+=gap;
            if (t->spans[i-1].query) result.afterQuery+=gap;
            if (gap>result.longestGap) result.longestGap=gap;
        }
    }
    t->count=0;
    t->stats=(G3ReplayStats){0};
    return result;
}

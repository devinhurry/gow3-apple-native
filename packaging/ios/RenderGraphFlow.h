// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "RenderGraph.h"

// One serial Metal queue owns a history. The PM4 graph, VideoOut and the
// interpolation worker must not share these slots or advance each other's
// sequence numbers. The current image stays pinned through GPU feedback.
typedef struct {
    unsigned width,height,top,levels,slots;
    bool native,vectorsOnly;
} G3FlowLayout;

typedef struct {
    unsigned current,previous,older;
    // Warp also reads an older color for its stationary-pixel test. Keep
    // the actual version before the two-slot plan overwrites that slot.
    uint64_t historyFrame;
    unsigned dispatches,copies;
    bool match;
} G3FlowPlan;

static inline G3FlowLayout g3FlowLayout(G3RGMode mode,unsigned w,unsigned h,bool vectorsOnly) {
    G3FlowLayout layout={.width=w,.height=h,.native=g3RGExecuting(mode),.vectorsOnly=vectorsOnly};
    unsigned x=(w+3)/4,y=(h+3)/4;
    for (unsigned i=0;i<5;i++) {
        if (x>=12 && y>=8) layout.top=i;
        x=(x+1)/2; y=(y+1)/2;
    }
    // Search starts at top. Nothing ever samples coarser levels.
    layout.levels=layout.native ? layout.top+1 : 5;
    layout.slots=layout.native ? 2 : 3;
    return layout;
}

static inline G3FlowPlan g3FlowPlan(G3FlowLayout layout,const uint64_t history[3],
                                    uint64_t frame,uint64_t last,bool reset,bool output) {
    unsigned k=frame%layout.slots,p=(k+layout.slots-1)%layout.slots;
    // In the two-slot layout k still holds frame-2 until the last warp read.
    unsigned older=(p+layout.slots-1)%layout.slots;
    bool match=!reset && (output || layout.vectorsOnly) && frame>=2 &&
               last==frame-1 && history[p]==last;
    if (!match || frame<3 || history[older]!=frame-2) older=p;
    return (G3FlowPlan){.current=k,.previous=p,.older=older,.match=match,
        .historyFrame=match && !layout.vectorsOnly ? history[older] : 0,
        .copies=(layout.vectorsOnly ? 0u : 1u)+match,
        .dispatches=layout.levels+(match ? layout.top+1+3+(layout.vectorsOnly ? 0 : 2) : 0)};
}

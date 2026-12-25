// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint64_t lo,hi,mapping,version,write;
} G3ShadowStamp;
typedef struct {
    bool unique, ambiguous, foreign, stored, resolved, bindingUnique;
    bool sameRoot, sameResolve, typedView, fullRoster;
    G3ShadowStamp producer, resolve, consumer;
    unsigned producerOrder, resolveOrder, consumerOrder;
} G3ShadowLineage;
static inline bool g3_shadow_stamp_equal(G3ShadowStamp a,G3ShadowStamp b) {
    return a.lo<a.hi && a.mapping && !(a.mapping&1) && a.write && !a.version && a.lo==b.lo && a.hi==b.hi &&
        a.mapping==b.mapping && a.version==b.version && a.write==b.write;
}
typedef enum { G3LineageUnknown,G3LineageRejected,G3LineageProvisional,G3LineageQualified } G3ShadowLineageState;
static inline G3ShadowLineageState g3_shadow_lineage(G3ShadowLineage w) {
    if(w.ambiguous || w.foreign) return G3LineageRejected;
    if(!w.unique || !w.stored || !w.bindingUnique || !w.typedView) return G3LineageUnknown;
    if(w.consumerOrder<=w.producerOrder || !g3_shadow_stamp_equal(w.producer,w.consumer))
        return G3LineageRejected;
    if(!w.sameRoot) {
        if(!w.resolved || !w.sameResolve) return G3LineageUnknown;
        if(w.resolveOrder<w.producerOrder || w.resolveOrder>=w.consumerOrder ||
           !g3_shadow_stamp_equal(w.producer,w.resolve)) return G3LineageRejected;
    }
    return w.fullRoster ? G3LineageQualified : G3LineageProvisional;
}

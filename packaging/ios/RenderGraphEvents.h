// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdatomic.h>
#include "Bootstrap.h"
#include "RenderGraphPackets.h"

// The serial PM4 producer never waits for this receipt. Only the existing
// ordered completion callback may advance it. Claim before touching guest
// memory to reject duplicate and out-of-order deliveries.
typedef struct {
    _Atomic uint64_t claimed, published;
} G3RGPublications;

static inline bool g3RGClaimRelease(G3RGPublications *queue,uint64_t ordinal) {
    if (!ordinal || atomic_load(&queue->published)!=ordinal-1) return false;
    uint64_t before=ordinal-1;
    return atomic_compare_exchange_strong(&queue->claimed,&before,ordinal);
}

static inline bool g3RGPublishRelease(G3RGPublications *queue,uint64_t ordinal) {
    if (!ordinal || atomic_load(&queue->claimed)!=ordinal) return false;
    uint64_t before=ordinal-1;
    return atomic_compare_exchange_strong(&queue->published,&before,ordinal);
}

typedef struct {
    unsigned bytes;
    bool closePass, defer;
} G3RGReleaseAction;

static inline bool g3RGReleasePolicy(G3Release event,bool strict,G3RGReleaseAction *action) {
    if (event.source>4 || event.interrupt>2 || (event.interrupt==1 && event.source)) return false;
    bool timestamp=!event.interrupt && (event.source==3 || event.source==4);
    *action=(G3RGReleaseAction){
        .bytes=!event.source ? 0 : event.source==1 ? 4 : 8,
        .closePass=!timestamp,
        .defer=timestamp || (!event.interrupt && !strict)
    };
    return true;
}

// Internal encoders may split a single callback. They never own a guest
// operation or a completion. Check the cumulative counts at every job seal.
static inline bool g3RGJobComplete(G3RenderGraph *graph,uint64_t delivered) {
    const uint64_t *k=graph->stats.kinds;
    uint64_t internal=k[G3RGSnapshot]+k[G3RGColorResolve]+k[G3RGDepthResolve]+k[G3RGScanout]+k[G3RGMigrate]+k[G3RGTemporalDepth];
    uint64_t events=k[G3RGQuery]+k[G3RGRelease]+k[G3RGDma]+k[G3RGFlush]+k[G3RGNoWork];
    uint64_t draws=k[G3RGGeometry]+k[G3RGPost];
    uint64_t dispatches=k[G3RGCopy]+k[G3RGAmbient]+k[G3RGVolume]+k[G3RGEmbedded];
    bool executing=g3RGExecuting(graph->mode);
    if ((graph->keepProjection && !executing) ||
        (!graph->keepProjection && graph->stats.projectionJoins) ||
        graph->stats.projectionJoins>graph->stats.clearLoads ||
        graph->stats.projectionJoins>k[G3RGGeometry]/2 ||
        graph->stats.outputPairs+graph->stats.exposurePairs+graph->stats.fillPairs>k[G3RGPost]/2 ||
        graph->stats.particleDepthPasses>graph->stats.fillPairs ||
        graph->stats.particleDepthPasses>graph->stats.clearLoads ||
        graph->stats.particleDepthPasses+graph->stats.particlePasses>k[G3RGGeometry] ||
        graph->stats.particlePasses>graph->stats.fillPairs ||
        (graph->stats.temporalDepthHits && (!executing || graph->stats.temporalDepthHits>=k[G3RGTemporalDepth])) ||
        (graph->stats.scanoutTableHits && (!executing || graph->stats.scanoutTableHits>=k[G3RGScanout])) ||
        graph->stats.resolveHits>graph->stats.resolveStores ||
        graph->stats.shadowHits>graph->stats.shadowStores || (!graph->tileResolve && graph->stats.shadowStores) ||
        graph->stats.resolveStores+graph->stats.shadowStores>k[G3RGColorResolve] ||
        (!executing && (graph->stats.resolveStores || graph->stats.shadowStores)) ||
        graph->stats.nativeClears!=(executing ? k[G3RGClear] : 0) ||
        graph->stats.nativeSyncs!=(executing ? k[G3RGDepthSync] : 0) ||
        (graph->stats.clearReuse && (!executing || graph->stats.clearReuse>=graph->stats.clearPasses)) ||
        graph->pendingClear || graph->clearSequence || graph->clearAction!=G3RGUnbound ||
        k[G3RGClear]!=graph->stats.clearLoads+graph->stats.clearPasses ||
        graph->stats.total!=graph->sequence || graph->sequence!=graph->owners+internal ||
        graph->owners!=events+draws+dispatches+k[G3RGClear]+k[G3RGDepthSync] ||
        (graph->mode==G3RGStrict && graph->stats.native!=draws) ||
        graph->stats.native!=(executing ? graph->stats.planned : 0) ||
        graph->stats.internalNative!=(executing ? internal : 0) ||
        graph->stats.dmaNative!=(executing ? k[G3RGDma] : 0) ||
        graph->stats.dmaFills+graph->stats.dmaDirect>k[G3RGDma] ||
        graph->stats.dmaDirect>graph->stats.dmaNative || k[G3RGDma]>k[G3RGFlush] ||
        graph->stats.dispatchNative!=(executing ? dispatches : 0) || delivered>k[G3RGRelease])
        graph->failed=true;
    return !graph->failed;
}

// Called only after the producer has stopped and the last timeline fence
// has completed its ordered post actions. Periodic reports may lag.
static inline bool g3RGDrained(G3RenderGraph *graph,G3RGPublications *queue) {
    uint64_t delivered=atomic_load(&queue->published);
    if (!graph->stats.jobs || delivered!=graph->stats.kinds[G3RGRelease] ||
        atomic_load(&queue->claimed)!=delivered || !g3RGPacketsComplete(graph) ||
        !g3RGJobComplete(graph,delivered)) graph->failed=true;
    return !graph->failed;
}

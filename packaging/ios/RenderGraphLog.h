// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "RenderGraph.h"
#include <stdio.h>

// One numeric record per job interval, including full-width counters.
// Keep the platform log envelope separate from the shared payload.
enum { G3RGReceiptBytes=2560 };

static inline bool g3RGReceipt(char *line,size_t capacity,const G3RenderGraph *graph,uint64_t delivered,bool final) {
    const __typeof__(graph->stats) *s=&graph->stats;
    const G3RGPacketCounts *p=&graph->packets;
    int n=snprintf(line,capacity,"render-graph mode=%u ops=%llu geometry=%llu eligible=%llu native=%llu changes=%llu "
                "post=%llu native_post=%llu joined=%llu output_pairs=%llu exposure_pairs=%llu fill_pairs=%llu particle_passes=%llu particle_depth_passes=%llu keep_projection=%u projection_joins=%llu direct_z1=%llu direct_z2=%llu grade_fetch=%llu composite_z2=%llu reuse_enabled=%u filter=%llu native_filter=%llu "
                "raw=%llu war=%llu waw=%llu no_blend=%llu no_stencil=%llu visible=%llu indirect=%llu feedback=%llu "
                "copy=%llu ambient=%llu volume=%llu embedded=%llu native_dispatch=%llu "
                "snapshot=%llu color_resolve=%llu resolve_stores=%llu resolve_hits=%llu shadow_stores=%llu shadow_hits=%llu depth_resolve=%llu "
                "scanout=%llu scanout_hits=%llu migrate=%llu temporal_depth=%llu temporal_hits=%llu native_internal=%llu preserved=%llu reused=%llu "
                "clears=%llu folded=%llu standalone=%llu depth_sync=%llu native_clear=%llu native_sync=%llu clear_reuse=%llu "
                "queries=%llu releases=%llu dma=%llu native_dma=%llu dma_direct=%llu dma_fills=%llu flushes=%llu delivered=%llu "
                "draw_packets=%llu conditional=%llu culled=%llu passed=%llu disabled=%llu gpu_predicated=%llu "
                "dispatch_packets=%llu empty_dispatch=%llu dma_packets=%llu empty_dma=%llu no_work=%llu jobs=%llu final=%u",
                (unsigned)graph->mode,s->total,s->kinds[G3RGGeometry],s->planned,s->native,
                s->changes,s->kinds[G3RGPost],s->postNative,s->joinedTables,s->outputPairs,s->exposurePairs,
                s->fillPairs,s->particlePasses,s->particleDepthPasses,(unsigned)graph->keepProjection,s->projectionJoins,
                s->directDepth[0],s->directDepth[1],
                s->gradeFetches,s->compositeReads,(unsigned)graph->reuseSnapshots,s->filters,s->filtersNative,
                s->raw,s->war,s->waw,s->noBlend,s->noStencil,s->visible,s->indirect,s->feedback,
                s->kinds[G3RGCopy],s->kinds[G3RGAmbient],s->kinds[G3RGVolume],
                s->kinds[G3RGEmbedded],s->dispatchNative,s->kinds[G3RGSnapshot],
                s->kinds[G3RGColorResolve],s->resolveStores,s->resolveHits,s->shadowStores,s->shadowHits,s->kinds[G3RGDepthResolve],
                s->kinds[G3RGScanout],s->scanoutTableHits,s->kinds[G3RGMigrate],s->kinds[G3RGTemporalDepth],s->temporalDepthHits,
                s->internalNative,s->preserved,s->reused,
                s->kinds[G3RGClear],s->clearLoads,s->clearPasses,s->kinds[G3RGDepthSync],
                s->nativeClears,s->nativeSyncs,s->clearReuse,
                s->kinds[G3RGQuery],s->kinds[G3RGRelease],s->kinds[G3RGDma],s->dmaNative,s->dmaDirect,s->dmaFills,
                s->kinds[G3RGFlush],delivered,
                p->draws,p->conditional,p->culled,p->passed,p->disabled,p->gpu,p->dispatches,
                p->emptyDispatch,p->dma,p->emptyDma,s->kinds[G3RGNoWork],s->jobs,(unsigned)final);
    return n>0 && (size_t)n<capacity;
}

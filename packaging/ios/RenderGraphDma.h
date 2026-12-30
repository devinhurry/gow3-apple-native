// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "MetalReplay.h"
#include "RenderGraphPackets.h"

extern uint64_t runtime_memory_metal_generation(void);

// Immediate guest memory effects have no Metal encoder. Keep the completed
// GPU wait, publish the original physical invalidation, then retire the node.
static inline BOOL g3PerformDma(G3RenderGraph *graph,G3MetalReplay *replay,G3Dma transfer) {
    G3DmaPlan memory={.transfer=transfer,.generation=runtime_memory_metal_generation()};
    G3RGPlan plan={0};
    if (!transfer.size || (memory.generation&1) ||
        (!transfer.fill && ![replay backingCurrent:transfer.source bytes:transfer.size physical:&memory.sourcePhysical]) ||
        ![replay backingCurrent:transfer.destination bytes:transfer.size physical:&memory.destinationPhysical] ||
        runtime_memory_metal_generation()!=memory.generation) return g3RGPacketFail(graph);
    memory.path=g3DmaPath(transfer,memory.sourcePhysical,memory.destinationPhysical,g3RGExecuting(graph->mode));
    if (!memory.path || (graph->mode && !g3RGPlanDma(graph,&memory,&plan)) ||
        !runtime_memory_execute_dma(&memory)) return g3RGPacketFail(graph);
    [replay invalidatePhysical:memory.destinationPhysical bytes:transfer.size cause:G3ColorDMA];
    return !graph->mode || g3RGCommit(graph,&plan,NULL);
}

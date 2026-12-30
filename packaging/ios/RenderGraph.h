// SPDX-License-Identifier: GPL-2.0-or-later
// Streaming graph for the serial PM4 producer. One node owns exactly one
// synchronous operation. Never retain guest pointers or wait for a whole frame.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "Dma.h"

typedef enum { G3RGReference, G3RGObserve, G3RGMixed, G3RGStrict } G3RGMode;
typedef enum {
    G3RGGeometry, G3RGPost, G3RGClear, G3RGDepthSync, G3RGCopy, G3RGAmbient, G3RGVolume, G3RGEmbedded,
    G3RGQuery, G3RGRelease, G3RGDma, G3RGFlush, G3RGSnapshot, G3RGColorResolve, G3RGDepthResolve,
    G3RGScanout, G3RGMigrate, G3RGTemporalDepth, G3RGNoWork, G3RGKindCount
} G3RGKind;

typedef enum {
    G3RGReady, G3RGOpaque, G3RGFeedback,
    G3RGUnsupported, G3RGReasonCount
} G3RGReason;

// A node consumes whole root allocations. Preserve the serial order for
// physical aliases, dynamic buffers and external consumers. Resource edges
// are *additional* dependencies, never authority to drop queue barriers.
enum { G3RGSlots=512, G3RGInputs=32, G3RGOutputs=3 };
typedef struct {
    uint64_t key, writer, reader;
} G3RGVersion;

typedef struct {
    uint64_t sequence, boundary, raw, war, waw;
    G3RGKind kind;
    G3RGReason reason;
    bool native, suppressBlend, suppressStencil, joinTables, visibility, indirect, gradeFetch, compositeDepth;
    uint8_t directDepthSamples,dmaPath;
    uint64_t queryPredecessor, snapshot;
} G3RGPlan;

typedef struct {
    uint64_t reads[G3RGInputs], writes[G3RGOutputs];
    unsigned readCount, writeCount, directDepthSamples;
    bool feedback, predicate, visibility, stencil, blend, sharedTable, gradeFetch, compositeDepth;
} G3RGAccess;

typedef struct {
    uint64_t draws,conditional,culled,passed,disabled,gpu,dispatches,emptyDispatch,dma,emptyDma;
} G3RGPacketCounts;

typedef enum { G3RGUnbound, G3RGLoadClear, G3RGStandaloneClear } G3RGClearAction;

typedef struct G3RenderGraph {
    G3RGPacketCounts packets;
    struct {
        uint64_t chunk,predicate,owners,indirect;
        unsigned word,op,nextWord;
        bool open,empty;
    } packet;
    G3RGVersion resources[G3RGSlots];
    uint64_t sequence, boundary, lastQuery, owners, dmaWait;
    struct { uint64_t source, image, sequence; bool transient; } copy;
    uint64_t reusable, pendingClear, clearSequence;
    // An encoder has to declare its resolve target before its first draw.
    // Store only program signatures here. Never reuse textures across jobs.
    uint64_t resolveHints[64];
    bool reuseSnapshots, tileResolve, keepProjection;
    G3RGKind lastKind;
    G3RGClearAction clearAction;
    uint16_t occupied[32];
    unsigned used;
    G3RGMode mode;
    struct {
        uint64_t jobs, total, planned, native, changes, windows, filters, filtersNative;
        uint64_t raw, war, waw, noBlend, noStencil, joinedTables, postNative;
        uint64_t visible, indirect, feedback, dispatchNative, internalNative, preserved, reused;
        uint64_t clearLoads, clearPasses, nativeClears, nativeSyncs, clearReuse, directDepth[2], gradeFetches, compositeReads;
        uint64_t projectionJoins, dmaDirect, dmaFills, dmaNative;
        uint64_t resolveStores, resolveHits, shadowStores, shadowHits;
        uint64_t exposurePairs,outputPairs,fillPairs,particlePasses,particleDepthPasses,scanoutTableHits,temporalDepthHits;
        uint64_t kinds[G3RGKindCount], reasons[G3RGReasonCount];
    } stats;
    bool lastNative, failed;
} G3RenderGraph;

static inline bool g3RGExecuting(G3RGMode mode) {
    return mode==G3RGMixed || mode==G3RGStrict;
}

// Hints select where to pay for an extra single-sample store, never
// whether an existing image is valid. A later split or target mismatch
// costs one unused store and removes the hint. Collisions only lose hits.
static inline uint64_t g3RGWriterSignature(uint64_t vs,uint64_t ps,bool split,bool query) {
    if (!vs || !ps) return 0;
    uint64_t x=vs^(ps*UINT64_C(0x9e3779b97f4a7c15));
    x^=x>>29;
    return ((x<<2) | (split ? 2u : 0u) | query);
}

static inline uint64_t *g3RGResolveHint(G3RenderGraph *graph,uint64_t signature) {
    return &graph->resolveHints[(signature*UINT64_C(0x9e3779b97f4a7c15))>>58];
}

static inline bool g3RGShouldResolve(G3RenderGraph *graph,uint64_t signature) {
    return signature && g3RGExecuting(graph->mode) && *g3RGResolveHint(graph,signature)==signature;
}

static inline void g3RGRecordResolve(G3RenderGraph *graph,uint64_t signature,bool consumed) {
    if (!signature || !g3RGExecuting(graph->mode)) return;
    uint64_t *hint=g3RGResolveHint(graph,signature);
    if (consumed) *hint=signature;
    else if (*hint==signature) *hint=0;
}

// Only the sRGB scene input can use the sRGB store. The shadow texture
// has the same storage layout but resolves through a linear UNORM view.
static inline bool g3RGSceneInput(const uint32_t *t,uintptr_t address,unsigned width,unsigned height) {
    return address && (((uintptr_t)t[0] | ((uintptr_t)(t[1]&63)<<32))<<8)==address &&
        ((t[1]>>20)&63)==10 && ((t[1]>>26)&15)==9 && (t[3]>>28)==14 &&
        ((t[3]>>12)&255)==16 && (t[2]&16383)+1==width && ((t[2]>>14)&16383)+1==height;
}

static inline bool g3RGConfigure(G3RenderGraph *graph,const char *observe,const char *run) {
    if (observe && strcmp(observe,"0") && strcmp(observe,"1")) return false;
    bool active=observe && *observe=='1';
    if (!run || !strcmp(run,"0")) graph->mode=active ? G3RGObserve : G3RGReference;
    else if (active) return false;
    else if (!strcmp(run,"1")) graph->mode=G3RGMixed;
    else if (!strcmp(run,"strict")) graph->mode=G3RGStrict;
    else return false;
    return true;
}

static inline bool g3RGOption(const G3RenderGraph *graph,const char *value,bool *option) {
    if (value && strcmp(value,"0") && strcmp(value,"1")) return false;
    if (value && *value=='1' && !g3RGExecuting(graph->mode)) return false;
    *option=value && *value=='1';
    return true;
}

// Only one private texture can be available. A second binding in the same
// draw cannot reuse the first binding's storage. Queue barriers must still
// order the previous vertex and fragment reads before the next blit.
static inline bool g3RGCanReuse(const G3RenderGraph *graph,uint64_t key) {
    return graph->reuseSnapshots && !graph->failed && key && key==graph->reusable;
}

// End the dependency window, not the Metal command buffer. The next node
// inherits an ordered external predecessor even when no resource is known.
static inline void g3RGSeal(G3RenderGraph *graph) {
    if (graph->used) {
        // Frequent predicate events usually close tiny windows. Touch only
        // their live entries. A dense window uses one contiguous clear.
        if (graph->used<=sizeof(graph->occupied)/sizeof(graph->occupied[0])) {
            for (unsigned i=0;i<graph->used;i++)
                graph->resources[graph->occupied[i]]=(G3RGVersion){0};
        } else memset(graph->resources,0,sizeof(graph->resources));
        graph->used=0;
        graph->stats.windows++;
    }
    graph->boundary=graph->sequence;
    graph->copy.sequence=0;
}

static inline G3RGVersion *g3RGSlot(G3RenderGraph *graph,uint64_t key) {
    _Static_assert(G3RGSlots==(1u<<9),"update the slot hash");
    unsigned slot=(unsigned)((key*UINT64_C(11400714819323198485))>>(64-9));
    for (unsigned i=0;i<G3RGSlots;i++) {
        G3RGVersion *v=&graph->resources[(slot+i)&(G3RGSlots-1)];
        if (!v->key || v->key==key) return v;
    }
    return NULL;
}

// A projection can defer only a discretionary queue cut. The normal
// owner, hazard, pass and query checks still apply to every later draw.
static inline bool g3RGProjectionProgram(uint64_t vs,uint64_t ps) {
    return (vs==UINT64_C(0xa80c854a2e2637ea) && ps==UINT64_C(0xa80c854a850abe7d)) ||
           (vs==UINT64_C(0xabe928359486ad3d) && ps==UINT64_C(0xabe928354c3bfeaa));
}

static inline bool g3RGKeepProjection(G3RenderGraph *g,uint64_t depth,uint64_t vs,uint64_t ps) {
    if (!g->keepProjection || !g3RGExecuting(g->mode) || g->failed || !depth ||
        !g->sequence || !g->lastNative || g->lastKind!=G3RGGeometry || g->pendingClear ||
        g->boundary==g->sequence || !g3RGProjectionProgram(vs,ps)) return false;
    const G3RGVersion *last=g3RGSlot(g,depth);
    return last && last->key==depth && last->writer==g->sequence && !last->reader;
}

static inline void g3RGMax(uint64_t *dest,uint64_t value) {
    if (*dest<value) *dest=value;
}

static inline bool g3RGDispatchKind(G3RGKind kind) {
    return kind==G3RGCopy || kind==G3RGAmbient || kind==G3RGVolume || kind==G3RGEmbedded;
}

static inline bool g3RGInternal(G3RGKind kind) {
    return kind==G3RGSnapshot || kind==G3RGColorResolve || kind==G3RGDepthResolve ||
           kind==G3RGScanout || kind==G3RGMigrate || kind==G3RGTemporalDepth;
}

// Use the latest predecessor of each hazard class. Earlier readers are
// ordered transitively on this single stream. Planning never publishes a
// version. A failed encoder cannot be retried against the same attachments.
static inline bool g3RGPlanOperation(G3RenderGraph *graph,G3RGKind kind,
                                const G3RGAccess *access,G3RGPlan *plan) {
    if (graph->failed || graph->mode==G3RGReference || (unsigned)kind>=G3RGKindCount ||
        graph->sequence==UINT64_MAX) return false;
    *plan=(G3RGPlan){.sequence=graph->sequence+1,.boundary=graph->boundary,.kind=kind,.reason=G3RGOpaque};
    const bool dispatch=g3RGDispatchKind(kind);
    const bool internal=g3RGInternal(kind);
    if (kind==G3RGNoWork) {
        plan->queryPredecessor=graph->packet.predicate;
        return !access && graph->packet.open && graph->packet.empty;
    }
    if (!access) return kind==G3RGQuery || kind==G3RGRelease || kind==G3RGFlush;
    const bool depth=kind==G3RGClear || kind==G3RGDepthSync;
    if (access->directDepthSamples && (kind!=G3RGPost || access->directDepthSamples>2 ||
        (access->directDepthSamples==2 && !g3RGExecuting(graph->mode)) ||
        (access->readCount!=1 && (access->readCount!=2 || access->reads[0]!=access->reads[1])) ||
        access->writeCount!=2)) return false;
    if (access->compositeDepth && (kind!=G3RGGeometry || !g3RGExecuting(graph->mode) ||
        access->readCount!=3 || access->writeCount!=2 || access->feedback || access->predicate ||
        access->visibility || access->blend || access->stencil)) return false;
    plan->compositeDepth=access->compositeDepth;
    plan->directDepthSamples=access->directDepthSamples;
    if (access->readCount>G3RGInputs || access->writeCount>G3RGOutputs) return false;
    if (depth) {
        if (graph->pendingClear || access->feedback) return false;
        if (kind==G3RGClear && (access->readCount || access->writeCount!=1)) return false;
        if (kind==G3RGDepthSync && (access->writeCount || access->readCount!=1)) return false;
    } else if (internal) {
        if (access->readCount!=1 || !access->writeCount || access->feedback ||
            access->writeCount>(kind==G3RGDepthResolve ? 2u : 1u)) return false;
    } else if (dispatch) {
        if (access->writeCount>1 || access->feedback) return false;
        if (kind==G3RGCopy && access->readCount!=access->writeCount) return false;
        if ((kind==G3RGAmbient || kind==G3RGVolume) && access->writeCount!=1) return false;
    } else if (!access->writeCount) return false;
    if (graph->used+access->readCount+access->writeCount>G3RGSlots/2)
        plan->boundary=graph->sequence;
    // A query snapshot can close an interval without closing its encoder.
    // Keep an explicit side-effect edge across resource window rolls.
    if ((access->predicate || access->visibility) && kind!=G3RGGeometry) return false;
    plan->visibility=access->visibility;
    plan->indirect=access->predicate;
    if (plan->visibility || plan->indirect) plan->queryPredecessor=graph->lastQuery;
    else if (!internal && graph->packet.open) plan->queryPredecessor=graph->packet.predicate;
    plan->reason=G3RGReady;
    // GradeFetch reads color(0) in the fragment, not through a sampled
    // texture. Slot 1 (the LUT) must be the only texture input. Keep the
    // attachment load as an explicit read of the previous color version.
    if (access->gradeFetch) {
        if (kind!=G3RGGeometry || !access->feedback || access->readCount!=1 || access->writeCount!=1 ||
            access->predicate || access->visibility || access->blend || access->stencil ||
            !access->writes[0] || access->reads[0]==access->writes[0]) return false;
        plan->gradeFetch=true;
        if (plan->boundary!=graph->sequence) plan->raw=g3RGSlot(graph,access->writes[0])->writer;
    } else if (access->feedback) {
        // Other feedback requires the exact source and image versions
        // preserved by a preceding private copy.
        if (kind!=G3RGGeometry) return false;
        plan->reason=G3RGFeedback;
        if (graph->copy.sequence && graph->copy.source==access->writes[0] &&
            plan->boundary<graph->copy.sequence &&
            g3RGSlot(graph,graph->copy.source)->writer<graph->copy.sequence &&
            g3RGSlot(graph,graph->copy.image)->writer==graph->copy.sequence) {
            for (unsigned i=0;i<access->readCount;i++) if (access->reads[i]==graph->copy.image) {
                plan->snapshot=graph->copy.sequence;
                plan->reason=G3RGReady;
            }
        }
    }
    for (unsigned i=0;i<access->readCount;i++) {
        uint64_t key=access->reads[i];
        if (!key) return false;
        if (plan->boundary!=graph->sequence)
            g3RGMax(&plan->raw,g3RGSlot(graph,key)->writer);
    }
    for (unsigned i=0;i<access->writeCount;i++) {
        uint64_t key=access->writes[i];
        if (!key) return false;
        for (unsigned j=0;j<access->readCount;j++)
            // Embedded kernels may read and write one shared staging root.
            // Their validated physical alias groups stay in a single dispatch.
            if (access->reads[j]==key && kind!=G3RGEmbedded) plan->reason=G3RGFeedback;
        for (unsigned j=0;j<i;j++)
            if (access->writes[j]==key) plan->reason=G3RGUnsupported;
        if (plan->boundary!=graph->sequence) {
            G3RGVersion *v=g3RGSlot(graph,key);
            g3RGMax(&plan->war,v->reader);
            g3RGMax(&plan->waw,v->writer);
        }
    }
    if (!depth && !internal && !dispatch && kind!=G3RGGeometry && kind!=G3RGPost) return false;
    plan->native=g3RGExecuting(graph->mode) && plan->reason==G3RGReady;
    // Reject before entering either encoder. A failed strict plan is
    // terminal even if a caller attempts to resubmit a different draw.
    if (graph->mode==G3RGStrict && !plan->native) {
        graph->failed=true;
        return false;
    }
    plan->suppressBlend=plan->native && kind==G3RGGeometry && !access->blend;
    plan->suppressStencil=plan->native && kind==G3RGGeometry && !access->stencil;
    plan->joinTables=plan->native && kind==G3RGPost && access->sharedTable;
    return true;
}

// A snapshot consumes all draws since the previous report. Allocate exactly
// one counter for the following interval, preserving accumulation across PSOs.
static inline bool g3RGCounter(unsigned first,unsigned count,unsigned used,unsigned reported,
                               uint64_t *byteOffset,bool *begin) {
    if (reported>used || used>count || (reported==used && used==count)) return false;
    *begin=reported==used;
    *byteOffset=((uint64_t)first+used-!*begin)*sizeof(uint64_t);
    return true;
}

// A DMA consumes exactly one successful wait from this PM4 walk. No
// command or earlier transfer may intervene between the wait and store.
static inline bool g3RGDmaReady(const G3RenderGraph *g) {
    return g->mode && !g->failed && g->sequence && g->sequence<UINT64_MAX &&
        g->dmaWait==g->sequence && !g->pendingClear && g->lastKind==G3RGFlush &&
        g->packet.open && g->packet.op==0x50 && !g->packet.empty && g->packet.owners==g->owners;
}

static inline bool g3RGPlanDma(const G3RenderGraph *g,const G3DmaPlan *memory,G3RGPlan *plan) {
    if (!g3RGDmaReady(g) || (memory->generation&1) || !memory->path ||
        memory->path!=g3DmaPath(memory->transfer,memory->sourcePhysical,memory->destinationPhysical,
                                g3RGExecuting(g->mode))) return false;
    *plan=(G3RGPlan){.sequence=g->sequence+1,.boundary=g->boundary,.kind=G3RGDma,.reason=G3RGReady,
                     .native=g3RGExecuting(g->mode),.dmaPath=memory->path};
    return true;
}

static inline bool g3RGCommit(G3RenderGraph *graph,const G3RGPlan *plan,const G3RGAccess *access) {
    if (graph->failed || graph->sequence+1!=plan->sequence ||
        (unsigned)plan->kind>=G3RGKindCount || (unsigned)plan->reason>=G3RGReasonCount ||
        (plan->kind==G3RGNoWork && (!graph->packet.open || !graph->packet.empty ||
            graph->owners!=graph->packet.owners || plan->queryPredecessor!=graph->packet.predicate ||
            graph->boundary!=plan->boundary)) ||
        (plan->reason==G3RGOpaque)!=(!access && plan->kind!=G3RGDma) ||
        (plan->kind==G3RGDma && (access || !g3RGDmaReady(graph) || plan->reason!=G3RGReady ||
            plan->boundary!=graph->boundary || plan->native!=g3RGExecuting(graph->mode) ||
            plan->dmaPath<G3DmaFill || plan->dmaPath>G3DmaSnapshot ||
            (!plan->native && plan->dmaPath==G3DmaDirect))) ||
        plan->compositeDepth!=(access && access->compositeDepth) ||
        plan->gradeFetch!=(access && access->gradeFetch) ||
        plan->directDepthSamples>2 || plan->directDepthSamples!=(access ? access->directDepthSamples : 0) ||
        ((plan->kind==G3RGClear || plan->kind==G3RGDepthSync) &&
         (!access || graph->pendingClear || plan->native!=g3RGExecuting(graph->mode) || plan->reason!=G3RGReady)) ||
        (graph->mode==G3RGStrict && access && (!plan->native || plan->reason!=G3RGReady))) {
        graph->failed=true;
        return false;
    }
    if (graph->boundary!=plan->boundary) g3RGSeal(graph);
    graph->sequence=plan->sequence;
    if (plan->kind==G3RGNoWork) {
        // Leave the dependency window, query producer and last native mode
        // unchanged. This decision has no corresponding GPU instruction.
        ++graph->stats.total;
        ++graph->stats.kinds[G3RGNoWork];
        ++graph->stats.reasons[G3RGOpaque];
        ++graph->owners;
        graph->lastKind=G3RGNoWork;
        return true;
    }
    if (!access) g3RGSeal(graph);
    else for (unsigned i=0;i<access->readCount+access->writeCount;i++) {
        bool read=i<access->readCount;
        uint64_t key=read ? access->reads[i] : access->writes[i-access->readCount];
        G3RGVersion *v=g3RGSlot(graph,key);
        if (!v->key) {
            if (graph->used<sizeof(graph->occupied)/sizeof(graph->occupied[0]))
                graph->occupied[graph->used]=(uint16_t)(v-graph->resources);
            v->key=key;
            graph->used++;
        }
        if (read) v->reader=plan->sequence;
        else { v->writer=plan->sequence; v->reader=0; }
    }
    if (graph->stats.total && graph->lastNative!=plan->native) graph->stats.changes++;
    graph->lastNative=plan->native;
    graph->stats.total++;
    graph->stats.kinds[plan->kind]++;
    graph->stats.reasons[plan->reason]++;
    if (g3RGInternal(plan->kind)) {
        graph->stats.internalNative+=plan->native;
        if (plan->kind==G3RGSnapshot || plan->kind==G3RGColorResolve) {
            graph->copy.source=access->reads[0];
            graph->copy.image=access->writes[0];
            graph->copy.sequence=plan->sequence;
            graph->copy.transient=plan->kind==G3RGSnapshot;
            if (graph->copy.transient) graph->reusable=0;
        }
    } else {
        graph->owners++;
        graph->lastKind=plan->kind;
    }
    if (plan->kind==G3RGDma) {
        graph->stats.dmaFills+=plan->dmaPath==G3DmaFill;
        graph->stats.dmaDirect+=plan->dmaPath==G3DmaDirect;
        graph->stats.dmaNative+=plan->native;
    }
    if (g3RGDispatchKind(plan->kind)) graph->stats.dispatchNative+=plan->native;
    else if (plan->kind==G3RGGeometry || plan->kind==G3RGPost) {
        graph->stats.native+=plan->native;
        graph->stats.planned+=plan->reason==G3RGReady;
    }
    graph->stats.raw+=plan->raw!=0;
    graph->stats.war+=plan->war!=0;
    graph->stats.waw+=plan->waw!=0;
    if (plan->visibility || plan->indirect || plan->kind==G3RGQuery) graph->lastQuery=plan->sequence;
    graph->stats.visible+=plan->visibility;
    graph->stats.indirect+=plan->indirect;
    graph->stats.feedback+=plan->reason==G3RGFeedback;
    graph->stats.preserved+=plan->snapshot && plan->reason==G3RGReady;
    if (graph->reuseSnapshots && plan->native && plan->snapshot && graph->copy.transient &&
        plan->snapshot==graph->copy.sequence) graph->reusable=graph->copy.image;
    graph->stats.postNative+=plan->native && plan->kind==G3RGPost;
    graph->stats.joinedTables+=plan->joinTables;
    graph->stats.compositeReads+=plan->compositeDepth;
    graph->stats.gradeFetches+=plan->gradeFetch;
    if (plan->directDepthSamples) ++graph->stats.directDepth[plan->directDepthSamples-1];
    graph->stats.noBlend+=plan->suppressBlend;
    graph->stats.noStencil+=plan->suppressStencil;
    // The CPU can immediately observe the transferred bytes. Do not infer
    // guest memory dependencies from transient Metal staging addresses.
    if (plan->kind==G3RGClear) {
        graph->pendingClear=access->writes[0];
        graph->clearSequence=plan->sequence;
    }
    if (plan->kind==G3RGDepthSync) graph->stats.nativeSyncs+=plan->native;
    if (plan->kind==G3RGCopy || plan->kind==G3RGEmbedded || plan->kind==G3RGDepthSync) g3RGSeal(graph);
    return true;
}


// The graph owns a pending full clear until exactly one physical pass
// consumes it. A resource window roll cannot cancel an attachment load.
static inline bool g3RGBindClear(G3RenderGraph *graph,uint64_t target,uint64_t sequence,bool folded) {
    if (graph->failed || !target || graph->pendingClear!=target || !sequence ||
        graph->clearSequence!=sequence || graph->clearAction!=G3RGUnbound) return false;
    graph->clearAction=folded ? G3RGLoadClear : G3RGStandaloneClear;
    return true;
}

static inline bool g3RGConsumeClear(G3RenderGraph *graph,uint64_t target,uint64_t sequence,bool folded) {
    if (graph->failed || !target || graph->pendingClear!=target || !sequence || graph->clearSequence!=sequence ||
        graph->clearAction!=(folded ? G3RGLoadClear : G3RGStandaloneClear)) {
        graph->failed=true;
        return false;
    }
    graph->pendingClear=graph->clearSequence=0;
    graph->clearAction=G3RGUnbound;
    graph->stats.nativeClears+=g3RGExecuting(graph->mode);
    if (folded) graph->stats.clearLoads++;
    else graph->stats.clearPasses++;
    return true;
}

// Each guest command owns one operation. A callback carrying a post
// prefix verifies its first owner separately when advancing the packet.
static inline bool g3RGVerifyOwner(G3RenderGraph *graph,uint64_t before,G3RGKind kind) {
    if (graph->failed || graph->owners!=before+1 || graph->lastKind!=kind) graph->failed=true;
    return !graph->failed;
}

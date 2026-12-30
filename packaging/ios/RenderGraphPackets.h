// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "RenderGraph.h"

// Source locations refer to one serial walk. Count each chunk when the
// walker actually enters it, including an IB visited more than once.
typedef enum { G3RGPredicateOff, G3RGPredicatePass, G3RGPredicateCull, G3RGPredicateGPU } G3RGPredicate;

static inline bool g3RGPacketFail(G3RenderGraph *g) {
    g->failed=true;
    return false;
}

// A rejected CPU predicate owns an operation, but has no Metal reads or
// writes. Do not end a pass or discard an already ordered attachment copy.
// Likewise, empty dispatches and DMA transfers do not need a command.
static inline bool g3RGPacketBegin(G3RenderGraph *g,uint64_t chunk,
                                   unsigned word,unsigned op,bool conditional,G3RGPredicate predicate,
                                   uint64_t source,bool empty) {
    if (!g->mode || g->failed || !chunk || g->packet.open) return g3RGPacketFail(g);
    g->packet.open=true;
    g->packet.owners=g->owners;
    g->packet.indirect=g->stats.indirect;
    g->packet.empty=empty;
    g->packet.chunk=chunk;
    g->packet.word=word;
    g->packet.op=op;
    g->packet.predicate=0;
    if (op==0x27 || op==0x2d) {
        if (empty || (unsigned)predicate>G3RGPredicateGPU) return g3RGPacketFail(g);
        ++g->packets.draws;
        if (conditional) {
            ++g->packets.conditional;
            if (predicate!=G3RGPredicateOff) {
                if (!source || source>g->lastQuery) return g3RGPacketFail(g);
                g->packet.predicate=source;
            }
            switch (predicate) {
                case G3RGPredicateCull: ++g->packets.culled; g->packet.empty=true; break;
                case G3RGPredicatePass: ++g->packets.passed; break;
                case G3RGPredicateGPU:
                    if (op!=0x27) return g3RGPacketFail(g);
                    ++g->packets.gpu;
                    ++g->packet.indirect;
                    break;
                case G3RGPredicateOff: ++g->packets.disabled; break;
            }
        }
    } else if (op==0x15) {
        ++g->packets.dispatches;
        g->packets.emptyDispatch+=empty;
    } else if (op==0x50) {
        ++g->packets.dma;
        g->packets.emptyDma+=empty;
    } else return g3RGPacketFail(g);
    return true;
}

static inline bool g3RGPacketEnd(G3RenderGraph *g) {
    if (g->failed || !g->packet.open || g->packet.nextWord || g->stats.indirect!=g->packet.indirect) return g3RGPacketFail(g);
    if (g->packet.empty) {
        G3RGPlan skip;
        if (!g3RGPlanOperation(g,G3RGNoWork,NULL,&skip) || !g3RGCommit(g,&skip,NULL)) return g3RGPacketFail(g);
    } else {
        G3RGKind kind=g->lastKind;
        bool valid=g->packet.op==0x50 ? kind==G3RGDma :
                   g->packet.op==0x15 ? g3RGDispatchKind(kind) :
                   kind==G3RGGeometry || kind==G3RGPost || kind==G3RGClear || kind==G3RGDepthSync;
        if (!valid || g->owners!=g->packet.owners+1) return g3RGPacketFail(g);
    }
    g->packet.open=false;
    return true;
}

// The PM4 walker retains at most one unconditional fullscreen draw. Keep
// its packet open until the first post actually commits, even if the second
// draw turns out to require a separate encoder.
static inline bool g3RGPostSuccessor(G3RenderGraph *g,uint64_t chunk,unsigned word,unsigned op,bool conditional) {
    if (g->failed || !g->packet.open || g->packet.op!=0x2d || op!=0x2d || conditional ||
        g->packet.empty || g->packet.predicate || g->packet.nextWord || g->packet.chunk!=chunk ||
        word<=g->packet.word || g->packet.owners!=g->owners) return g3RGPacketFail(g);
    g->packet.nextWord=word;
    return true;
}

static inline bool g3RGCommitPost(G3RenderGraph *g,const G3RGPlan *plan,const G3RGAccess *access) {
    if (plan->kind!=G3RGPost || !g3RGCommit(g,plan,access)) return g3RGPacketFail(g);
    unsigned word=g->packet.nextWord;
    if (!word) return true;
    g->packet.nextWord=0;
    return g3RGPacketEnd(g) && g3RGPacketBegin(g,g->packet.chunk,word,0x2d,false,G3RGPredicateOff,0,false);
}

// Both guest results remain visible. Exposure reads the first write,
// output overwrites the fill, and mapped fills have independent targets.
// The second mapped fill must retain its own prior readers and writer.
// Preflight both operations before encoding, then re-plan the second
// against the actual resource versions published by the first.
typedef enum { G3RGOutputPair, G3RGExposurePair, G3RGFillPair } G3RGPair;

static inline bool g3RGPlanPostPair(G3RenderGraph *g,G3RGPair pair,
        const G3RGAccess *first,const G3RGAccess *last,G3RGPlan *head,G3RGPlan *tail) {
    if (!g->packet.nextWord || first->writeCount!=1 || last->writeCount!=1 ||
        (unsigned)pair>G3RGFillPair || first->readCount!=(pair==G3RGExposurePair) ||
        last->readCount!=(pair!=G3RGFillPair)) return g3RGPacketFail(g);
    if (pair==G3RGExposurePair) {
        if (first->writes[0]!=last->reads[0] || first->reads[0]==last->writes[0]) return g3RGPacketFail(g);
    } else if ((first->writes[0]==last->writes[0])!=(pair==G3RGOutputPair)) return g3RGPacketFail(g);
    if (g->used+4>G3RGSlots/2) g3RGSeal(g);
    if (!g3RGPlanOperation(g,G3RGPost,first,head) || head->reason!=G3RGReady ||
        !g3RGPlanOperation(g,G3RGPost,last,tail) || tail->reason!=G3RGReady) return g3RGPacketFail(g);
    return true;
}

static inline bool g3RGCommitPostPair(G3RenderGraph *g,G3RGPair pair,
        const G3RGAccess *first,const G3RGAccess *last,const G3RGPlan *head,const G3RGPlan *tail) {
    G3RGPlan actual;
    if (!g->packet.nextWord || !g3RGCommitPost(g,head,first) ||
        !g3RGPlanOperation(g,G3RGPost,last,&actual) || actual.reason!=G3RGReady ||
        actual.joinTables!=tail->joinTables || actual.native!=tail->native ||
        (pair==G3RGFillPair
            ? (actual.raw!=tail->raw || actual.war!=tail->war || actual.waw!=tail->waw)
            : (pair==G3RGExposurePair ? actual.raw : actual.waw)!=head->sequence) ||
        !g3RGCommitPost(g,&actual,last)) return g3RGPacketFail(g);
    if (pair==G3RGFillPair) ++g->stats.fillPairs;
    else if (pair==G3RGExposurePair) ++g->stats.exposurePairs;
    else ++g->stats.outputPairs;
    return true;
}

// Count packets in the decoder and operations in the encoder independently.
// A skipped PM4 draw is not a rendered draw, even if its target was visible.
static inline bool g3RGPacketsComplete(G3RenderGraph *g) {
    const uint64_t *k=g->stats.kinds;
    const G3RGPacketCounts *p=&g->packets;
    if (g->packet.open || p->draws!=k[G3RGGeometry]+k[G3RGPost]+k[G3RGClear]+k[G3RGDepthSync]+p->culled ||
        p->conditional>p->draws || p->conditional!=p->culled+p->passed+p->disabled+p->gpu ||
        p->gpu!=g->stats.indirect || p->dma!=k[G3RGDma]+p->emptyDma ||
        p->dispatches!=k[G3RGCopy]+k[G3RGAmbient]+k[G3RGVolume]+k[G3RGEmbedded]+p->emptyDispatch ||
        k[G3RGNoWork]!=p->culled+p->emptyDispatch+p->emptyDma) g->failed=true;
    return !g->failed;
}

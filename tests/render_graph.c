// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include "RenderGraphEvents.h"
#include "RenderGraphFlow.h"
#define G3_HOST_EOP_PROBE 1
#include "FixedReplay.h"

static G3RGPlan draw(G3RenderGraph *g,G3RGAccess input) {
    G3RGPlan p;
    uint64_t serial=g->sequence;
    assert(g3RGPlanOperation(g,G3RGGeometry,&input,&p));
    assert(g->sequence==serial);
    assert(g3RGCommit(g,&p,&input));
    return p;
}

static void projections(void) {
    const uint64_t vs=UINT64_C(0xa80c854a2e2637ea),ps=UINT64_C(0xa80c854a850abe7d);
    G3RenderGraph g={.mode=G3RGStrict};
    G3RGAccess z={.writes={11},.writeCount=1};
    draw(&g,z);
    assert(!g3RGKeepProjection(&g,11,vs,ps));
    assert(g3RGOption(&g,"1",&g.keepProjection));
    assert(g3RGKeepProjection(&g,11,vs,ps));
    assert(!g3RGKeepProjection(&g,12,vs,ps) && !g3RGKeepProjection(&g,11,vs+1,ps));
    const uint64_t alpha=UINT64_C(0xabe928359486ad3d),cutout=UINT64_C(0xabe928354c3bfeaa);
    assert(!g3RGKeepProjection(&g,11,alpha,ps) && g3RGKeepProjection(&g,11,alpha,cutout));
    G3RenderGraph copy=g;
    copy.pendingClear=11;
    assert(!g3RGKeepProjection(&copy,11,vs,ps));
    copy=g;
    copy.mode=G3RGObserve;
    assert(!g3RGKeepProjection(&copy,11,vs,ps));
    copy=g;
    g3RGSeal(&copy);
    assert(!g3RGKeepProjection(&copy,11,vs,ps));
    G3RGAccess sample={.reads={11},.readCount=1,.writes={12},.writeCount=1};
    assert(draw(&g,sample).raw==1 && !g3RGKeepProjection(&g,11,vs,ps));
    assert(draw(&g,z).war==2 && g3RGKeepProjection(&g,11,vs,ps));
    G3RGPlan query;
    assert(g3RGPlanOperation(&g,G3RGQuery,NULL,&query) && g3RGCommit(&g,&query,NULL));
    assert(!g3RGKeepProjection(&g,11,vs,ps));
}

static void postPairs(void) {
    for (unsigned kind=0;kind<2;kind++) for (unsigned mode=G3RGObserve;mode<=G3RGStrict;mode++) {
        const G3RGPair pair=kind ? G3RGExposurePair : G3RGOutputPair;
        bool exposure=pair==G3RGExposurePair;
        G3RenderGraph g={.mode=mode};
        G3RGPlan head,tail;
        G3RGAccess first={.reads={1},.readCount=exposure,.writes={2},.writeCount=1,.sharedTable=!exposure};
        G3RGAccess last={.reads={exposure ? 2u : 1u},.readCount=1,.writes={exposure ? 3u : 2u},.writeCount=1};
        assert(g3RGPacketBegin(&g,5,0,0x2d,false,G3RGPredicateOff,0,false));
        for (unsigned error=0;error<4;error++) {
            G3RenderGraph bad=g;
            assert(!g3RGPostSuccessor(&bad,error==0 ? 6 : 5,error==1 ? 0 : 3,error==2 ? 0x27 : 0x2d,error==3));
            assert(bad.failed);
        }
        assert(g3RGPostSuccessor(&g,5,33,0x2d,false));
        G3RenderGraph bad=g;
        assert(!g3RGPacketEnd(&bad));
        bad=g;
        assert(!g3RGPostSuccessor(&bad,5,40,0x2d,false));
        bad=g;
        G3RGAccess wrong=last;
        wrong.reads[0]=wrong.writes[0];
        assert(!g3RGPlanPostPair(&bad,pair,&first,&wrong,&head,&tail) && bad.failed);
        // A texture probe or diagnostic may execute the two draws separately.
        G3RenderGraph split=g;
        assert(g3RGPlanOperation(&split,G3RGPost,&first,&head) && g3RGCommitPost(&split,&head,&first));
        assert(split.packet.word==33 && !split.packet.nextWord && split.packet.open);
        assert(g3RGPlanOperation(&split,G3RGPost,&last,&tail) && g3RGCommitPost(&split,&tail,&last));
        assert(g3RGPacketEnd(&split) && g3RGPacketsComplete(&split) && g3RGJobComplete(&split,0));
        assert(!split.stats.exposurePairs && !split.stats.outputPairs);
        assert(g3RGPlanPostPair(&g,pair,&first,&last,&head,&tail) && !g.owners && !g.sequence);
        assert(g3RGCommitPostPair(&g,pair,&first,&last,&head,&tail));
        assert(g3RGPacketEnd(&g) && g3RGPacketsComplete(&g) && g3RGJobComplete(&g,0));
        assert(g.owners==2 && g.packets.draws==2 && g.stats.kinds[G3RGPost]==2);
        assert(g.stats.exposurePairs==exposure && g.stats.outputPairs==!exposure);
        assert(g.stats.raw==exposure && g.stats.waw==!exposure);
        assert(g.stats.native==(mode==G3RGObserve ? 0 : 2));
        assert(!memcmp(g.resources,split.resources,sizeof(g.resources)));
        if (!exposure) {
            G3RGAccess scale={.reads={2},.readCount=1,.writes={3},.writeCount=1};
            G3RGAccess migrate={.reads={3},.readCount=1,.writes={4},.writeCount=1};
            G3RGPlan p;
            assert(g3RGPlanOperation(&g,G3RGScanout,&scale,&p) && p.raw==2 && p.native==tail.native);
            assert(g3RGCommit(&g,&p,&scale));
            assert(g3RGPlanOperation(&g,G3RGMigrate,&migrate,&p) && p.raw==3);
            assert(g3RGCommit(&g,&p,&migrate));
            assert(g.owners==2 && g.sequence==4 && g.lastKind==G3RGPost);
            assert(g3RGPacketsComplete(&g) && g3RGJobComplete(&g,0));
            G3RenderGraph invalid=g;
            invalid.stats.scanoutTableHits=1;
            assert(!g3RGJobComplete(&invalid,0));
            invalid=g;
            scale.writes[0]=scale.reads[0];
            if (mode==G3RGStrict) assert(!g3RGPlanOperation(&invalid,G3RGScanout,&scale,&p) && invalid.failed);
        }
        assert(!g3RGCommitPostPair(&g,pair,&first,&last,&head,&tail));
    }
}

static void mappedFills(void) {
    for (unsigned mode=G3RGObserve;mode<=G3RGStrict;mode++) {
        G3RenderGraph g={.mode=mode};
        G3RGAccess a={.writes={17},.writeCount=1,.sharedTable=true};
        G3RGAccess b={.writes={18},.writeCount=1,.sharedTable=true};
        G3RGAccess depth={.reads={18},.readCount=1,.writes={19},.writeCount=1};
        G3RGPlan head,tail;
        // A prior owner and consumer of the second color must survive
        // planning and committing the independent first write.
        assert(g3RGPacketBegin(&g,3,0,0x2d,false,G3RGPredicateOff,0,false));
        draw(&g,b);
        assert(g3RGPacketEnd(&g));
        assert(g3RGPacketBegin(&g,3,4,0x2d,false,G3RGPredicateOff,0,false));
        draw(&g,depth);
        assert(g3RGPacketEnd(&g));
        assert(g3RGPacketBegin(&g,3,8,0x2d,false,G3RGPredicateOff,0,false));
        assert(g3RGPostSuccessor(&g,3,12,0x2d,false));
        G3RenderGraph bad=g;
        assert(!g3RGPlanPostPair(&bad,G3RGFillPair,&a,&a,&head,&tail) && bad.failed);
        bad=g;
        assert(!g3RGPlanPostPair(&bad,G3RGFillPair,&a,&depth,&head,&tail) && bad.failed);
        G3RenderGraph split=g;
        assert(g3RGPlanOperation(&split,G3RGPost,&a,&head) && g3RGCommitPost(&split,&head,&a));
        assert(g3RGPlanOperation(&split,G3RGPost,&b,&tail) && g3RGCommitPost(&split,&tail,&b));
        assert(g3RGPacketEnd(&split));
        assert(g3RGPlanPostPair(&g,G3RGFillPair,&a,&b,&head,&tail));
        assert(!head.waw && !head.war && tail.waw==1 && tail.war==2);
        bad=g;
        G3RGPlan invalid=tail;
        invalid.war=0;
        assert(!g3RGCommitPostPair(&bad,G3RGFillPair,&a,&b,&head,&invalid) && bad.failed);
        assert(g3RGCommitPostPair(&g,G3RGFillPair,&a,&b,&head,&tail));
        assert(g3RGPacketEnd(&g) && g3RGPacketsComplete(&g) && g3RGJobComplete(&g,0));
        assert(g.stats.fillPairs==1 && !g.stats.outputPairs && !g.stats.exposurePairs);
        assert(!memcmp(g.resources,split.resources,sizeof(g.resources)));
        assert(g3RGSlot(&g,17)->writer==3 && g3RGSlot(&g,18)->writer==4 && g3RGSlot(&g,19)->writer==2);
        bad=g;
        bad.stats.particleDepthPasses=1;
        assert(!g3RGJobComplete(&bad,0));
    }
}

static void packets(void) {
    G3RenderGraph g={.mode=G3RGStrict};
    G3RGPlan p;
    G3RGAccess a={.writes={10},.writeCount=1};
    assert(g3RGPlanOperation(&g,G3RGQuery,NULL,&p) && g3RGCommit(&g,&p,NULL));
    assert(g3RGPacketBegin(&g,1,10,0x27,true,G3RGPredicatePass,1,false));
    assert(draw(&g,a).queryPredecessor==1 && g3RGPacketEnd(&g));
    assert(g3RGPacketBegin(&g,1,16,0x27,true,G3RGPredicateGPU,1,false));
    a.predicate=true;
    assert(draw(&g,a).indirect && g3RGPacketEnd(&g));
    a.predicate=false;
    assert(g3RGPacketBegin(&g,2,0,0x2d,false,G3RGPredicateCull,1,false));
    assert(!draw(&g,a).queryPredecessor && g3RGPacketEnd(&g));
    assert(g3RGPacketBegin(&g,2,3,0x2d,false,G3RGPredicateOff,0,false));
    a.writes[0]=11;
    assert(g3RGPlanOperation(&g,G3RGClear,&a,&p) && g3RGCommit(&g,&p,&a) && g3RGPacketEnd(&g));
    G3RGAccess snapshot={.reads={10},.readCount=1,.writes={20},.writeCount=1};
    assert(g3RGPlanOperation(&g,G3RGSnapshot,&snapshot,&p) && g3RGCommit(&g,&p,&snapshot));
    uint64_t boundary=g.boundary,copy=g.copy.sequence;
    assert(!g3RGPlanOperation(&g,G3RGNoWork,NULL,&p));
    assert(g3RGPacketBegin(&g,2,6,0x2d,true,G3RGPredicateCull,1,false));
    assert(g3RGPlanOperation(&g,G3RGNoWork,NULL,&p) && p.queryPredecessor==1 && g3RGPacketEnd(&g));
    assert(g.lastQuery==3 && g.pendingClear==11 && copy && g.copy.sequence==copy && g.boundary==boundary);
    assert(g3RGBindClear(&g,11,5,true));
    assert(g3RGSlot(&g,10)->writer==4 && g3RGConsumeClear(&g,11,5,true));
    assert(g3RGPacketsComplete(&g) && !g3RGPacketEnd(&g) && g.failed);
    for (unsigned fault=0;fault<7;fault++) {
        g=(G3RenderGraph){.mode=G3RGStrict};
        assert(g3RGPacketBegin(&g,1,0,0x27,false,G3RGPredicateOff,0,false));
        switch (fault) {
            case 0: assert(!g3RGPacketBegin(&g,1,6,0x27,false,G3RGPredicateOff,0,false)); break;
            case 1: assert(!g3RGPacketsComplete(&g)); break;
            case 2: assert(!g3RGPacketEnd(&g)); break;
            case 3: draw(&g,a); draw(&g,a); assert(!g3RGPacketEnd(&g)); break;
            case 4:
                assert(g3RGPlanOperation(&g,G3RGFlush,NULL,&p) && g3RGCommit(&g,&p,NULL));
                assert(!g3RGPacketEnd(&g));
                break;
            case 5:
                a.predicate=true;
                draw(&g,a);
                assert(!g3RGPacketEnd(&g));
                break;
            case 6:
                g=(G3RenderGraph){.mode=G3RGStrict};
                assert(!g3RGPacketBegin(&g,1,0,0x27,true,G3RGPredicatePass,0,false));
                break;
        }
        assert(g.failed);
    }
}

static void flow(void) {
    G3FlowLayout observe=g3FlowLayout(G3RGObserve,64,38,false);
    assert(!observe.native && observe.slots==3 && observe.top==0 && observe.levels==5);
    G3FlowLayout fg=g3FlowLayout(G3RGMixed,322,194,false);
    assert(fg.native && fg.slots==2 && fg.top==2 && fg.levels==3);
    uint64_t history[3]={2,1,0};
    G3FlowPlan p=g3FlowPlan(fg,history,3,2,false,true);
    assert(p.match && p.older==p.current && p.previous!=p.current && p.historyFrame==1);
    assert(p.dispatches==11 && p.copies==2);
    assert(!g3FlowPlan(fg,history,3,2,true,true).match);
    assert(!g3FlowPlan(fg,history,3,2,false,false).match);
    assert(!g3FlowPlan(fg,history,3,1,false,true).match);
    assert(!g3FlowPlan(fg,history,5,4,false,true).match);
    history[1]=0;
    p=g3FlowPlan(fg,history,3,2,false,true);
    assert(p.match && p.older==p.previous && p.historyFrame==2);
    G3FlowLayout vectors=g3FlowLayout(G3RGStrict,1280,720,true);
    assert(vectors.native && vectors.top==4 && vectors.levels==5);
    p=g3FlowPlan(vectors,history,3,2,false,false);
    assert(p.match && !p.historyFrame && p.dispatches==13 && p.copies==1);
    p=g3FlowPlan(vectors,history,1,0,false,false);
    assert(!p.match && p.dispatches==5 && !p.copies);
}

static void directDepth(void) {
    G3RenderGraph g={.mode=G3RGStrict};
    G3RGPlan p;
    G3RGAccess src={.writes={8},.writeCount=1};
    uint64_t writer=draw(&g,src).sequence;
    // Stencil and depth are two views of one resource. Both consumers
    // depend on the source draw even though no extraction node exists.
    G3RGAccess a={.reads={8,8},.readCount=2,.writes={9,10},.writeCount=2,.directDepthSamples=2};
    assert(g3RGPlanOperation(&g,G3RGPost,&a,&p) && p.raw==writer && p.native);
    assert(g3RGCommit(&g,&p,&a));
    a.readCount=1;
    a.writes[0]=11; a.writes[1]=12;
    assert(g3RGPlanOperation(&g,G3RGPost,&a,&p) && p.raw==writer && p.native);
    assert(g3RGCommit(&g,&p,&a));
    assert(draw(&g,src).war==p.sequence);
    assert(g.stats.directDepth[1]==2 && !g.stats.kinds[G3RGDepthResolve]);
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.readCount=2;
    a.reads[1]=13;
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    a.readCount=1;
    a.writeCount=1;
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    a.writeCount=2;
    a.directDepthSamples=4;
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    g=(G3RenderGraph){.mode=G3RGObserve};
    a.directDepthSamples=2;
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    a.directDepthSamples=1;
    assert(g3RGPlanOperation(&g,G3RGPost,&a,&p) && !p.native && g3RGCommit(&g,&p,&a));
    assert(g.stats.directDepth[0]==1 && !g.stats.directDepth[1]);
    assert(g3RGPlanOperation(&g,G3RGPost,&a,&p));
    a.directDepthSamples=2;
    assert(!g3RGCommit(&g,&p,&a) && g.failed);
}

static void resolveStores(void) {
    const uintptr_t address=UINT64_C(0x10000000100);
    uint32_t t[]={1,(9u<<26)|(10u<<20)|1u,1279|(719u<<14),(14u<<28)|(1u<<16)};
    assert(g3RGSceneInput(t,address,1280,720));
    assert(!g3RGSceneInput(t,address+256,1280,720));
    assert(!g3RGSceneInput(t,address,640,720));
    t[1]^=9u<<26;
    assert(!g3RGSceneInput(t,address,1280,720));
    t[1]^=9u<<26;
    t[3]^=1u<<16;
    assert(!g3RGSceneInput(t,address,1280,720));
    G3RenderGraph g={.mode=G3RGObserve};
    assert(!g3RGOption(&g,"1",&g.tileResolve));
    uint64_t signature=g3RGWriterSignature(7,9,false,false);
    assert(!g3RGWriterSignature(0,9,false,false));
    g3RGRecordResolve(&g,signature,true);
    assert(!g3RGShouldResolve(&g,signature));
    g.mode=G3RGStrict;
    assert(!g3RGShouldResolve(&g,signature));
    g3RGRecordResolve(&g,signature,true);
    assert(g3RGShouldResolve(&g,signature));
    assert(!g3RGShouldResolve(&g,g3RGWriterSignature(7,9,true,false)));
    assert(!g3RGShouldResolve(&g,g3RGWriterSignature(7,9,false,true)));
    g3RGRecordResolve(&g,signature,false);
    assert(!g3RGShouldResolve(&g,signature));
    G3RGAccess producer={.writes={2,3},.writeCount=2};
    uint64_t writer=draw(&g,producer).sequence;
    G3RGAccess a={.reads={2},.readCount=1,.writes={4},.writeCount=1};
    G3RGPlan p;
    assert(g3RGPlanOperation(&g,G3RGColorResolve,&a,&p) && p.raw==writer && p.native);
    assert(g3RGCommit(&g,&p,&a) && g.owners==1);
    g.stats.resolveStores++;
    g.stats.resolveHits++;
    assert(g3RGJobComplete(&g,0));
    G3RenderGraph tile=g;
    tile.stats.resolveStores=tile.stats.resolveHits=0;
    tile.stats.shadowStores=tile.stats.shadowHits=1;
    assert(g3RGOption(&tile,NULL,&tile.tileResolve) && !g3RGJobComplete(&tile,0));
    tile.failed=false;
    assert(g3RGOption(&tile,"1",&tile.tileResolve) && g3RGJobComplete(&tile,0));
    ++tile.stats.shadowHits;
    assert(!g3RGJobComplete(&tile,0));
    assert(draw(&g,((G3RGAccess){.reads={4},.readCount=1,.writes={5},.writeCount=1})).raw==p.sequence);
    g.stats.resolveHits++;
    assert(!g3RGJobComplete(&g,0));
    g.failed=false;
    g.stats.resolveStores++;
    assert(!g3RGJobComplete(&g,0));
}

static void composite(void) {
    G3RenderGraph g={.mode=G3RGObserve};
    G3RGAccess a={.reads={7,8,9},.readCount=3,.writes={10,11},.writeCount=2,.compositeDepth=true};
    G3RGAccess depth={.writes={7},.writeCount=1};
    G3RGPlan p;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    g.mode=G3RGStrict;
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    a.readCount=2;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.readCount=3;
    a.writeCount=1;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.writeCount=2;
    a.feedback=true;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.feedback=false;
    uint64_t writer=draw(&g,depth).sequence;
    p=draw(&g,a);
    assert(p.native && p.compositeDepth && p.raw==writer && g.stats.compositeReads==1);
    assert(draw(&g,depth).war==p.sequence);
    assert(g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.compositeDepth=false;
    assert(!g3RGCommit(&g,&p,&a) && g.failed);
}

static void gradeFetch(void) {
    uint64_t region[15]={[7]=1280,[8]=720,[9]=1};
    assert(g3FixedWholeCopy(region,1280,720));
    for (unsigned i=2;i<15;i++) {
        ++region[i];
        assert(!g3FixedWholeCopy(region,1280,720));
        --region[i];
    }
    G3RenderGraph g={.mode=G3RGStrict};
    G3RGPlan p;
    G3RGAccess color={.writes={9},.writeCount=1};
    G3RGAccess a={.reads={7},.readCount=1,.writes={9},.writeCount=1,.feedback=true,.gradeFetch=true};
    uint64_t writer=draw(&g,color).sequence;
    p=draw(&g,a);
    assert(p.native && p.gradeFetch && p.raw==writer && p.waw==writer && !p.snapshot);
    assert(g.stats.gradeFetches==1 && !g.stats.preserved && !g.stats.feedback);
    assert(draw(&g,color).waw==p.sequence);
    a.feedback=false;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.feedback=true;
    a.blend=true;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.blend=false;
    a.reads[0]=9;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.reads[0]=7;
    a.writeCount=2;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.writeCount=1;
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    assert(g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.gradeFetch=false;
    assert(!g3RGCommit(&g,&p,&a) && g.failed);
}

static void dmaOwnership(void) {
    G3DmaPlan copy={.transfer={0x10000,0x20000,1024,0,false},
                    .generation=2,.sourcePhysical=0,.destinationPhysical=1024,.path=G3DmaDirect};
    assert(g3DmaPath(copy.transfer,0,1024,true)==G3DmaDirect);
    assert(g3DmaPath(copy.transfer,0,1023,true)==G3DmaSnapshot);
    assert(g3DmaPath(copy.transfer,1023,0,true)==G3DmaSnapshot);
    assert(g3DmaPath(copy.transfer,0,0,true)==G3DmaSnapshot);
    assert(g3DmaPath(copy.transfer,0,UINT64_MAX-1,true)==G3DmaNone);
    G3RenderGraph g={.mode=G3RGStrict};
    G3RGPlan p;
    assert(!g3RGPlanOperation(&g,G3RGDma,NULL,&p));
    assert(g3RGPlanOperation(&g,G3RGFlush,NULL,&p) && g3RGCommit(&g,&p,NULL));
    assert(g3RGPacketBegin(&g,1,1,0x50,false,G3RGPredicateOff,0,false));
    assert(!g3RGPlanDma(&g,&copy,&p)); // a flush alone never proves a completed wait
    g.dmaWait=g.sequence;
    G3DmaPlan invalid=copy;
    invalid.generation++;
    assert(!g3RGPlanDma(&g,&invalid,&p));
    invalid=copy;
    invalid.destinationPhysical--;
    assert(!g3RGPlanDma(&g,&invalid,&p));
    assert(g3RGPlanDma(&g,&copy,&p) && p.native && !g.stats.dmaDirect);
    G3RenderGraph wrong=g;
    wrong.packet.op=0x15;
    assert(!g3RGCommit(&wrong,&p,NULL) && wrong.failed && !wrong.stats.dmaDirect);
    wrong=g;
    G3RGPlan bypass=p;
    bypass.native=false;
    assert(!g3RGCommit(&wrong,&bypass,NULL) && wrong.failed);
    assert(g3RGCommit(&g,&p,NULL) && g.boundary==g.sequence);
    assert(g.stats.dmaDirect==1 && g.stats.dmaNative==1 && g3RGPacketEnd(&g));
    assert(g3RGPacketsComplete(&g) && g3RGJobComplete(&g,0));
    wrong=g;
    wrong.stats.dmaFills++;
    assert(!g3RGJobComplete(&wrong,0));
    wrong=g;
    wrong.stats.dmaNative=0;
    assert(!g3RGJobComplete(&wrong,0));
    assert(g3RGPacketBegin(&g,1,8,0x50,false,G3RGPredicateOff,0,false));
    assert(!g3RGPlanDma(&g,&copy,&p)); // wait already consumed
    assert(!g3RGCommit(&g,&p,NULL) && g.failed && g.stats.dmaDirect==1);
}

int main(void) {
    dmaOwnership();
    resolveStores();
    composite();
    gradeFetch();
    directDepth();
    flow();
    packets();
    projections();
    postPairs();
    mappedFills();
    uint32_t live[]={0,0x01020304u,0x01020304u},replay[]={0,0x01020305u,0x00020500u};
    G3FixedDiff diff=g3FixedDiff(live,replay,3);
    assert(diff.pixels==2 && diff.first==1 && diff.peak==4);
    assert(diff.channels[0]==2 && diff.channels[1]==1 && !diff.channels[2] && diff.channels[3]==1);
    diff=g3FixedDiff(live,live,3);
    assert(!diff.pixels && diff.first==3 && !diff.peak);
    uint32_t liveAB[]={0,0,0,0,0,0},failedAB[]={0,1,1,0,1,1};
    uint32_t armA[]={0,1,0,1,0,1},armB[]={0,1,1,0,1,0};
    uint8_t moving[]={0,0,0,1,2,3};
    G3FixedVariation v=g3FixedVariation(liveAB,failedAB,armA,armB,moving,6);
    assert(v.movingA==2 && v.movingB==2 && v.stableSplit==1 && v.stableVsLive==1);
    assert(v.initialMismatch==4 && v.movingMismatch==2);
    G3RGPublications queue={0};
    assert(!g3RGClaimRelease(&queue,0) && !g3RGClaimRelease(&queue,2));
    assert(!g3RGPublishRelease(&queue,1));
    assert(g3RGClaimRelease(&queue,1) && !g3RGClaimRelease(&queue,1));
    assert(!g3RGClaimRelease(&queue,2) && g3RGPublishRelease(&queue,1));
    assert(!g3RGPublishRelease(&queue,1) && g3RGClaimRelease(&queue,2));
    assert(g3RGPublishRelease(&queue,2));
    G3RenderGraph stopped={.mode=G3RGStrict,.stats.jobs=1};
    G3RGPlan release;
    assert(g3RGPlanOperation(&stopped,G3RGRelease,NULL,&release) && g3RGCommit(&stopped,&release,NULL));
    G3RGPublications receipts={0};
    G3RenderGraph incomplete=stopped;
    assert(g3RGJobComplete(&incomplete,0) && !g3RGDrained(&incomplete,&receipts));
    incomplete=stopped;
    assert(g3RGClaimRelease(&receipts,1) && !g3RGDrained(&incomplete,&receipts));
    assert(g3RGPublishRelease(&receipts,1) && g3RGDrained(&stopped,&receipts));
    assert(g3RGClaimRelease(&receipts,2) && !g3RGDrained(&stopped,&receipts));
    G3RGReleaseAction action;
    for (unsigned strict=0;strict<2;strict++)
        for (unsigned source=0;source<=5;source++) for (unsigned irq=0;irq<=3;irq++) {
            G3Release event={.source=source,.interrupt=irq};
            bool valid=g3RGReleasePolicy(event,strict,&action);
            assert(valid==(source<=4 && irq<=2 && (irq!=1 || !source)));
            if (!valid) continue;
            assert(action.bytes==(source==0 ? 0 : source==1 ? 4 : 8));
            assert(action.closePass==(irq || source<3));
            assert(action.defer==(!irq && (source>=3 || !strict)));
        }
    G3RenderGraph g={0};
    G3RGPlan p;
    assert(!g3RGConfigure(&g,"1","strict"));
    assert(g3RGConfigure(&g,NULL,"strict") && g.mode==G3RGStrict && g3RGOption(&g,"1",&g.reuseSnapshots));
    G3RGAccess strict={.writes={10},.writeCount=1};
    assert(draw(&g,strict).native && g3RGJobComplete(&g,0));
    strict.feedback=true;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&strict,&p) && p.reason==G3RGFeedback);
    assert(g.failed && g.sequence==1 && !g3RGJobComplete(&g,0));
    strict.feedback=false;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&strict,&p));
    g=(G3RenderGraph){.mode=G3RGStrict};
    assert(g3RGPlanOperation(&g,G3RGPost,&strict,&p) && p.native);
    p.native=false;
    assert(!g3RGCommit(&g,&p,&strict) && g.failed && !g.sequence);
    g=(G3RenderGraph){.mode=G3RGStrict};
    strict.writes[1]=10;
    strict.writeCount=2;
    assert(!g3RGPlanOperation(&g,G3RGPost,&strict,&p) && p.reason==G3RGUnsupported && g.failed);
    g=(G3RenderGraph){0};
    assert(g3RGConfigure(&g,NULL,NULL) && !g.mode);
    assert(!g3RGConfigure(&g,"1","1"));
    assert(!g3RGConfigure(&g,NULL,"02"));
    assert(g3RGConfigure(&g,"1","0"));
    G3RGAccess a={.writes={12},.writeCount=1};
    assert(!draw(&g,a).native && g.stats.planned==1);
    assert(g3RGConfigure(&g,"0","1"));
    G3RGAccess b={.writes={22},.writeCount=1,.reads={12},.readCount=1};
    p=draw(&g,b);
    assert(p.native && p.raw==1 && !p.war && !p.waw && p.suppressBlend && p.suppressStencil);
    a.reads[0]=22;
    a.readCount=1;
    a.visibility=true;
    p=draw(&g,a);
    assert(p.native && p.visibility && !p.queryPredecessor && p.raw==2 && p.war==2 && p.waw==1);
    b.blend=b.stencil=true;
    p=draw(&g,b);
    assert(p.native && !p.suppressBlend && !p.suppressStencil && p.raw==3 && p.war==3 && p.waw==2);
    b.predicate=true;
    p=draw(&g,b);
    assert(p.native && p.indirect && p.queryPredecessor==3 && g.lastQuery==5);
    b.predicate=false;
    b.reads[0]=22;
    assert(draw(&g,b).reason==G3RGFeedback);
    b.reads[0]=12;
    b.writes[1]=22;
    b.writeCount=2;
    assert(draw(&g,b).reason==G3RGUnsupported);
    assert(g3RGPlanOperation(&g,G3RGFlush,NULL,&p) && g3RGCommit(&g,&p,NULL));
    assert(!g.used && g.boundary==g.sequence);
    a.visibility=false;
    p=draw(&g,a);
    assert(!p.raw && !p.war && !p.waw && p.boundary==8 && g.stats.changes==3);
    assert(!g3RGCommit(&g,&p,&a) && g.failed);
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));

    g=(G3RenderGraph){.mode=G3RGMixed};
    uint64_t offset;
    bool begin;
    assert(g3RGCounter(9,2,0,0,&offset,&begin) && begin && offset==72);
    assert(g3RGCounter(9,2,1,0,&offset,&begin) && !begin && offset==72);
    assert(g3RGCounter(9,2,1,1,&offset,&begin) && begin && offset==80);
    assert(g3RGCounter(9,2,2,1,&offset,&begin) && !begin && offset==80);
    assert(!g3RGCounter(9,2,2,2,&offset,&begin));
    assert(!g3RGCounter(9,2,0,1,&offset,&begin));
    assert(!g3RGCounter(9,2,3,1,&offset,&begin));
    assert(g3RGPlanOperation(&g,G3RGQuery,NULL,&p) && g3RGCommit(&g,&p,NULL));
    a.visibility=a.predicate=true;
    p=draw(&g,a);
    assert(p.native && p.queryPredecessor==1 && g.stats.indirect==1 && g.stats.visible==1);
    assert(!g3RGPlanOperation(&g,G3RGPost,&a,&p));
    a.visibility=a.predicate=false;
    G3RGAccess post={.writes={1},.writeCount=1,.sharedTable=true};
    assert(g3RGPlanOperation(&g,G3RGPost,&post,&p));
    assert(p.native && p.joinTables && !p.suppressStencil && !p.suppressBlend);
    assert(g3RGCommit(&g,&p,&post));
    post.sharedTable=false;
    assert(g3RGPlanOperation(&g,G3RGPost,&post,&p) && !p.joinTables);
    assert(g3RGCommit(&g,&p,&post) && g.stats.joinedTables==1 && g.stats.postNative==2);
    g=(G3RenderGraph){.mode=G3RGMixed};
    G3RGAccess dispatch={.reads={7},.readCount=1,.writes={7},.writeCount=1};
    assert(g3RGPlanOperation(&g,G3RGEmbedded,&dispatch,&p) && p.native);
    assert(g3RGCommit(&g,&p,&dispatch) && !g.used && g.boundary==1);
    assert(g3RGVerifyOwner(&g,0,G3RGEmbedded));
    assert(!g3RGPlanOperation(&g,G3RGCopy,NULL,&p));
    dispatch=(G3RGAccess){0};
    assert(!g3RGPlanOperation(&g,G3RGVolume,&dispatch,&p));
    assert(g3RGPlanOperation(&g,G3RGCopy,&dispatch,&p) && p.native);
    assert(g3RGCommit(&g,&p,&dispatch));
    dispatch.writeCount=1;
    dispatch.writes[0]=12;
    assert(!g3RGPlanOperation(&g,G3RGCopy,&dispatch,&p));
    assert(g3RGPlanOperation(&g,G3RGAmbient,&dispatch,&p) && p.native);
    assert(g3RGCommit(&g,&p,&dispatch));
    assert(g3RGPlanOperation(&g,G3RGVolume,&dispatch,&p) && p.waw==3);
    assert(g3RGCommit(&g,&p,&dispatch));
    assert(g.stats.dispatchNative==4 && !g.stats.native && g.stats.total==4);
    assert(!g3RGVerifyOwner(&g,3,G3RGCopy) && g.failed);
    g=(G3RenderGraph){.mode=G3RGObserve};
    assert(g3RGPlanOperation(&g,G3RGEmbedded,&dispatch,&p) && !p.native);
    assert(g3RGCommit(&g,&p,&dispatch) && !g.stats.dispatchNative);
    assert(!g3RGVerifyOwner(&g,1,G3RGEmbedded) && g.failed);
    g=(G3RenderGraph){.mode=G3RGMixed};
    assert(!g3RGOption(&g,"yes",&g.reuseSnapshots) && g3RGOption(&g,"1",&g.reuseSnapshots));
    assert(!g3RGCanReuse(&g,6));
    G3RGAccess snapshot={.reads={5},.readCount=1,.writes={6},.writeCount=1};
    G3RGAccess feedback={.reads={6},.readCount=1,.writes={5},.writeCount=1,.feedback=true};
    assert(!draw(&g,feedback).native);
    assert(g3RGPlanOperation(&g,G3RGSnapshot,&snapshot,&p) && p.native && p.raw==1);
    assert(g3RGCommit(&g,&p,&snapshot) && g.owners==1 && g.stats.internalNative==1);
    assert(!g3RGCanReuse(&g,6));
    p=draw(&g,feedback);
    assert(p.snapshot==2 && p.raw==2 && p.war==2 && p.native && g.stats.preserved==1);
    assert(g3RGVerifyOwner(&g,1,G3RGGeometry));
    assert(g3RGCanReuse(&g,6) && !g3RGCanReuse(&g,5));
    assert(!draw(&g,feedback).native); // The draw rewrote the source.
    assert(g3RGPlanOperation(&g,G3RGColorResolve,&snapshot,&p) && g3RGCommit(&g,&p,&snapshot));
    assert(g3RGPlanOperation(&g,G3RGFlush,NULL,&p) && g3RGCommit(&g,&p,NULL));
    assert(!draw(&g,feedback).native);
    snapshot.writes[1]=7;
    snapshot.writeCount=2;
    assert(!g3RGPlanOperation(&g,G3RGSnapshot,&snapshot,&p));
    assert(g3RGPlanOperation(&g,G3RGDepthResolve,&snapshot,&p) && g3RGCommit(&g,&p,&snapshot));
    assert(!g3RGPlanOperation(&g,G3RGDepthResolve,NULL,&p));
    snapshot.writeCount=1;
    assert(g3RGPlanOperation(&g,G3RGSnapshot,&snapshot,&p) && g3RGCommit(&g,&p,&snapshot));
    assert(!g3RGCanReuse(&g,6));
    assert(g3RGPlanOperation(&g,G3RGColorResolve,&snapshot,&p) && g3RGCommit(&g,&p,&snapshot));
    assert(draw(&g,feedback).native && !g3RGCanReuse(&g,6));
    g=(G3RenderGraph){.mode=G3RGObserve};
    assert(!g3RGOption(&g,"1",&g.reuseSnapshots) && g3RGOption(&g,"0",&g.reuseSnapshots));
    g=(G3RenderGraph){.mode=G3RGMixed};
    G3RGAccess clear={.writes={8},.writeCount=1}, sync={.reads={8},.readCount=1};
    assert(!g3RGPlanOperation(&g,G3RGClear,NULL,&p));
    assert(!g3RGPlanOperation(&g,G3RGDepthSync,&clear,&p));
    assert(g3RGPlanOperation(&g,G3RGClear,&clear,&p) && g3RGCommit(&g,&p,&clear));
    assert(!g3RGPlanOperation(&g,G3RGDepthSync,&sync,&p));
    assert(!g3RGPlanOperation(&g,G3RGClear,&clear,&p));
    assert(g3RGBindClear(&g,8,1,true) && !g3RGBindClear(&g,8,1,true));
    assert(g3RGConsumeClear(&g,8,1,true));
    assert(g3RGPlanOperation(&g,G3RGDepthSync,&sync,&p) && p.raw==1);
    assert(g3RGCommit(&g,&p,&sync) && g.boundary==2);
    assert(g3RGPlanOperation(&g,G3RGClear,&clear,&p) && g3RGCommit(&g,&p,&clear));
    g3RGSeal(&g);
    assert(!g3RGBindClear(&g,8,1,false) && g3RGBindClear(&g,8,3,false));
    assert(g3RGConsumeClear(&g,8,3,false));
    assert(g.stats.clearLoads==1 && g.stats.clearPasses==1 && !g.stats.planned);
    assert(g.stats.nativeClears==2 && g.stats.nativeSyncs==1);
    assert(g3RGJobComplete(&g,0));
    assert(!g3RGConsumeClear(&g,8,3,false) && g.failed);
    g=(G3RenderGraph){.mode=G3RGMixed};
    assert(g3RGPlanOperation(&g,G3RGRelease,NULL,&p) && g3RGCommit(&g,&p,NULL));
    assert(g3RGJobComplete(&g,0) && g3RGJobComplete(&g,1));
    assert(!g3RGJobComplete(&g,2) && g.failed);
    g=(G3RenderGraph){.mode=G3RGMixed};
    assert(g3RGPlanOperation(&g,G3RGClear,&clear,&p) && g3RGCommit(&g,&p,&clear));
    assert(!g3RGConsumeClear(&g,9,1,true) && g.failed);
    for (unsigned fault=0;fault<7;fault++) {
        g=(G3RenderGraph){.mode=G3RGStrict};
        assert(g3RGPlanOperation(&g,G3RGClear,&clear,&p) && p.native);
        if (!fault) {
            p.native=false;
            assert(!g3RGCommit(&g,&p,&clear) && g.failed);
            continue;
        }
        assert(g3RGCommit(&g,&p,&clear));
        if (fault==5 || fault==6) {
            if (fault==6) assert(g3RGBindClear(&g,8,1,false));
            assert(!g3RGConsumeClear(&g,8,1,true) && g.failed);
            continue;
        }
        assert(g3RGBindClear(&g,8,1,true) && g3RGConsumeClear(&g,8,1,true));
        if (fault==1) {
            assert(g3RGPlanOperation(&g,G3RGClear,&clear,&p) && g3RGCommit(&g,&p,&clear));
            assert(!g3RGConsumeClear(&g,8,1,false) && g.failed); // same texture, stale clear
            continue;
        }
        assert(g3RGPlanOperation(&g,G3RGDepthSync,&sync,&p) && p.native);
        if (fault==2) {
            p.native=false;
            assert(!g3RGCommit(&g,&p,&sync) && g.failed);
            continue;
        }
        assert(g3RGCommit(&g,&p,&sync) && g3RGJobComplete(&g,0));
        if (fault==3) g.stats.nativeSyncs=0;
        else g.stats.nativeClears=0;
        assert(!g3RGJobComplete(&g,0) && g.failed);
    }
    g=(G3RenderGraph){.mode=G3RGMixed};
    // Clear the last sparse entry, the first dense entry and hash
    // collisions. No previous-window reader/writer may survive a boundary.
    for (unsigned count=31;count<=33;count++) {
        for (unsigned i=1;i<=count;i++) {
            G3RGAccess out={.writes={i},.writeCount=1};
            assert(!draw(&g,out).waw);
        }
        assert(g.used==count);
        assert(g3RGPlanOperation(&g,G3RGQuery,NULL,&p) && g3RGCommit(&g,&p,NULL));
        for (unsigned i=0;i<G3RGSlots;i++) assert(!g.resources[i].key);
    }
    g=(G3RenderGraph){.mode=G3RGMixed};
    // Exercise colliding keys, wrap the window, then read a prior window.
    for (uint64_t i=1;i<4000;i++) {
        a.writes[0]=i*512;
        p=draw(&g,a);
        assert(!p.raw && !p.waw && g.used<=G3RGSlots/2);
    }
    assert(g.stats.windows>1 && g.stats.total==3999 && g.stats.native==3999);
    a.reads[0]=512;
    assert(!draw(&g,a).raw);
    a.readCount=G3RGInputs+1;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    a.readCount=0;
    a.writes[0]=0;
    assert(!g3RGPlanOperation(&g,G3RGGeometry,&a,&p));
    return 0;
}

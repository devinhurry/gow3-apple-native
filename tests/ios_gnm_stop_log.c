// SPDX-License-Identifier: GPL-2.0-or-later
// Native ARM64 fixture: real Submit -> CommandStream -> MobileLog with no
// guest executable, renderer, disk archive, or iPhone required.
#include "Bootstrap.h"
#include "MobileLog.h"
#include "RenderGraphEvents.h"
#include "runtime.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int32_t g3_submit(uint32_t,const uint32_t **,const uint32_t *,
                         const uint32_t **,const uint32_t *);
extern int32_t g3_submit_done(void);
_Thread_local bool g3PS4ComputeEncoderOpen;
static _Atomic(const char *) posted;
static bool rejectSeal;
static uint64_t query[16];
static _Alignas(256) uint8_t exposureProgram[256];
static unsigned exposureDraws;
static const uint32_t badRegister[]={0x80000000,0xc0016900,0x400,0x12345678};

void gow3_ios_post_stop(const char *reason) { atomic_store(&posted,reason); }
static G3RenderGraph graph;
static uint64_t visible[16];
static unsigned syncs;
struct G3RenderGraph *gow3_ios_render_graph(void) { return graph.mode ? &graph : NULL; }
int gow3_ios_stopping(void) { return atomic_load(&posted)!=NULL; }
uint32_t g3FlipProgress(void) { abort(); }
int g3WaitForFlipProgress(uint32_t observed) { (void)observed; abort(); }
_Noreturn void gow3_ios_stop(const char *reason) { (void)reason; abort(); }
_Noreturn void gow3_ios_missing(const char *reason) { (void)reason; abort(); }
static unsigned drains;
static atomic_bool holdSeal,insideSeal;
int gow3_ios_flush(int mode) {
    if (mode==G3_GRAPH_DRAIN) ++drains;
    if (mode==G3_SEAL && atomic_load(&holdSeal)) {
        atomic_store(&insideSeal,true);
        while (atomic_load(&holdSeal)) usleep(100);
    }
    return !rejectSeal || mode!=G3_SEAL;
}
unsigned gow3_ios_slot(uintptr_t address) { (void)address; return 16; }
int gow3_ios_draw(const G3Draw *draw) {
    if (graph.mode) {
        assert(draw->depth_sync && !draw->gpu_predicate);
        ++syncs;
        G3RGAccess access={.reads={7},.readCount=1};
        G3RGPlan plan;
        return g3RGPlanOperation(&graph,G3RGDepthSync,&access,&plan) && g3RGCommit(&graph,&plan,&access);
    }
    assert(draw->context && draw->shader && draw->format==0x61714 && draw->color_samples==1);
    assert(!draw->index_address && draw->index_count==1 && draw->instances==1 && !draw->strip && !draw->samples_passed);
    assert(draw->vs==0xa1234567 && draw->ps==0xa1234567 && draw->width==8 && draw->height==8);
    ++exposureDraws;
    return 1;
}
int gow3_ios_checked_pair(uint64_t vs,uint64_t ps) { (void)vs; (void)ps; return 0; }
int gow3_ios_dma(G3Dma dma) { (void)dma; abort(); }
int gow3_ios_release(G3Release event) { (void)event; abort(); }
int gow3_ios_query(uintptr_t address,int predicate) {
    if (!graph.mode) return address==(uintptr_t)query && !predicate;
    assert((address==(uintptr_t)query || address==(uintptr_t)visible) && predicate==G3_TEST_PREDICATE);
    G3RGPlan p;
    return g3RGPlanOperation(&graph,G3RGQuery,NULL,&p) && g3RGCommit(&graph,&p,NULL);
}
void gow3_ios_eop(void) { abort(); }
uint64_t runtime_read_tsc(void) { abort(); }
uint64_t runtime_tsc_frequency(void) { abort(); }
int runtime_memory_is_mapped(uintptr_t address,uint64_t size) {
    return address!=0 && (address!=(uintptr_t)query || size<=sizeof(query));
}
void runtime_memory_read_backing(uintptr_t address,void *dst,uint64_t size) {
    assert(runtime_memory_is_mapped(address,size));
    memcpy(dst,(const void *)address,size);
}
int runtime_memory_write_backing_tracked(uintptr_t a,const void *p,uint64_t n,uint64_t *physical) {
    (void)a; (void)p; (void)n; (void)physical;
    return 0;
}

static void submit(const uint32_t *words,uint32_t bytes) {
    assert(g3_submit(1,&words,&bytes,NULL,NULL)==0);
    assert(g3_submit_done()==0);
    (void)g3_submit(0,NULL,NULL,NULL,NULL); // existing serial retirement boundary
}

static const char *incomplete_exposure(const char *test) {
    static const uint32_t programStart[2]={0xbeeb03ff,0};
    static const uint64_t id=UINT64_C(0xa1234567);
    memcpy(exposureProgram,programStart,sizeof(programStart));
    memcpy(exposureProgram+8,"OrbShdr\7",8);
    memcpy(exposureProgram+24,&id,sizeof(id));
    uintptr_t program=(uintptr_t)exposureProgram, q=(uintptr_t)query;
    unsigned samples=!strcmp(test,"exposure-msaa") ? 0x1000 : 0;
    unsigned stages=!strcmp(test,"exposure-stage") ? 1 : 0;
    unsigned gs=!strcmp(test,"exposure-gs") ? 1 : 0;
    unsigned control=!strcmp(test,"exposure-depth") ? 0x36 : 0x30;
    unsigned stream=!strcmp(test,"exposure-streamout") ? 1 : 0;
    int queried=!strcmp(test,"exposure-query");
    uint32_t words[]={
        0xc0001200,0,
        0xc0027600,0x48,(uint32_t)(program>>8),(uint32_t)(program>>40),
        0xc0027600,0x08,(uint32_t)(program>>8),(uint32_t)(program>>40),
        0xc0017900,0x242,4,
        0xc0016900,0x0d,8|(8<<16),
        0xc0026900,0x8e,15,15,
        0xc0016900,0x200,control,
        0xc0016900,0x290,gs,
        0xc0016900,0x2d5,stages,
        0xc0016900,0x2e5,stream,
        0xc0026900,0x31c,0x61714,samples,
        0xc0024600,0x139,(uint32_t)q,(uint32_t)(q>>32),
        0xc0012d00,1,2
    };
    if (!queried) {
        // Drop the ZPASS begin, keep the exact same DRAW_INDEX_AUTO.
        memmove(words+sizeof(words)/4-7,words+sizeof(words)/4-3,12);
    }
    submit(words,(uint32_t)sizeof(words)-(queried ? 0 : 16));
    assert(exposureDraws==!strcmp(test,"exposure"));
    return exposureDraws ? NULL : "GNM primitive count";
}

static void conditional_packets(void) {
    // The same culled IB is entered twice. Its invalid mesh parameters must
    // never be fetched, and neither a query nor a clear may leak across reset.
    const uint32_t skipped[]={0xc0042701,0,0,0,0,0};
    uintptr_t ib=(uintptr_t)skipped, hidden=(uintptr_t)query, shown=(uintptr_t)visible;
    for (unsigned i=0;i<16;i++) query[i]=visible[i]=UINT64_C(1)<<63;
    ++visible[1];
    static const uint32_t start[]={0xbeeb03ff,0};
    uint64_t cs=UINT64_C(0x2bde139b5f05c855);
    memcpy(exposureProgram,start,sizeof(start));
    memcpy(exposureProgram+8,"OrbShdr\7",8);
    memcpy(exposureProgram+24,&cs,sizeof(cs));
    uintptr_t program=(uintptr_t)exposureProgram;
    uint32_t packets[]={
        0xc0012000,(uint32_t)hidden,0x10100|(uint32_t)(hidden>>32),
        0xc0023f00,(uint32_t)ib,(uint32_t)(ib>>32),6,
        0xc0023f00,(uint32_t)ib,(uint32_t)(ib>>32),6,
        0xc0012d01,3,2,
        0xc0017600,9,256,0xc0017600,0x49,256,
        0xc0016900,0,0x60,0xc0017900,0x242,0x11,
        0xc0012d00,3,2, // unconditional, even with a false predicate
        0xc0012000,(uint32_t)shown,0x10100|(uint32_t)(shown>>32),
        0xc0012d01,3,2, // CPU accepted
        0xc0012000,0,0,0xc0012d01,3,2, // predication disabled
        0xc0027600,0x20c,(uint32_t)(program>>8),(uint32_t)(program>>40),
        0xc0037600,0x207,8,8,1,0xc0031500,0,5,1,1, // no workgroups
        0xc0055000,0,0,0,0,0,0 // no DMA bytes
    };
    graph.mode=G3RGStrict;
    submit(packets,sizeof(packets));
    assert(!atomic_load(&posted) && g3RGPacketsComplete(&graph) && g3RGJobComplete(&graph,0));
    assert(syncs==3 && graph.packet.chunk==4 && graph.packet.op==0x50);
    assert(graph.packets.draws==6 && graph.packets.conditional==5 && graph.packets.culled==3);
    assert(graph.packets.disabled==1 && graph.packets.passed==1 && !graph.packets.gpu);
    assert(graph.packets.emptyDispatch==1 && graph.packets.emptyDma==1);
    assert(graph.stats.kinds[G3RGNoWork]==5 && graph.stats.kinds[G3RGQuery]==2);
}

int main(int argc,char **argv) {
    assert(argc==3 && g3_mobile_log_start(argv[1]) && g3_mobile_log_capture_stdio());
    assert(!setenv("G3_METAL_STATS","0",1));
    const uint32_t good[]={0x80000000};
    submit(good,sizeof(good));
    assert(!atomic_load(&posted));
    const char *expected;
    if (!strcmp(argv[2],"conditions")) {
        conditional_packets();
        expected=NULL;
    } else if (!strcmp(argv[2],"packet")) {
        submit(badRegister,sizeof(badRegister));
        expected="GNM register range";
    } else if (!strcmp(argv[2],"indirect")) {
        uintptr_t ptr=(uintptr_t)badRegister;
        // One finished DCB run, then an indirect run whose failing packet is
        // at dword 1 in that IB, not dword 1 in the submission.
        const uint32_t indirect[]={0x80000000,0xc0023f00,(uint32_t)ptr,(uint32_t)(ptr>>32),4};
        submit(indirect,sizeof(indirect));
        expected="GNM register range";
    } else if (!strcmp(argv[2],"walk")) {
        const uint32_t truncated[]={0x80000000,0xc0126900};
        submit(truncated,sizeof(truncated));
        expected="GNM truncated DCB";
    } else if (!strcmp(argv[2],"query")) {
        uintptr_t ptr=(uintptr_t)query;
        const uint32_t begin[]={0xc0024600,0x139,(uint32_t)ptr,(uint32_t)(ptr>>32)};
        submit(begin,sizeof(begin));
        expected="GNM unfinished visibility query";
    } else if (!strcmp(argv[2],"submit")) {
        rejectSeal=true;
        submit(good,sizeof(good));
        expected="Metal 4 submission completion";
    } else if (!strcmp(argv[2],"writeback")) {
        assert(!gow3_ios_publish((G3Release){1,0,1,0},NULL));
        assert(!gow3_ios_publish((G3Release){1,0,1,0},NULL));
        expected="GNM completion writeback";
    } else if (!strncmp(argv[2],"exposure",8)) {
        expected=incomplete_exposure(argv[2]);
    } else {
        assert(!strcmp(argv[2],"privacy"));
        const G3GnmStop bogus={G3_GNM_PACKET,123,99,0x69,true};
        g3_mobile_log_gnm_stop(&bogus,"GNM register range\n/private/token\001",77);
        fputs("GNM worker stopped: GNM register range\001/private/token\n",stderr);
        expected=NULL;
    }
    if (expected) assert(atomic_load(&posted) && !strcmp(atomic_load(&posted),expected));
    else assert(!atomic_load(&posted));
    if (graph.mode) {
        assert(!g3_finish_render_graph() && !drains);
        const uint32_t *words=good;
        uint32_t bytes=sizeof(good);
        atomic_store(&holdSeal,true);
        assert(!g3_submit(1,&words,&bytes,NULL,NULL));
        while (!atomic_load(&insideSeal)) usleep(100);
        assert(g3_request_render_graph_stop() && !g3_request_render_graph_stop());
        assert(!gow3_ios_stopping() && !drains);
        atomic_store(&holdSeal,false);
        while (!gow3_ios_stopping()) usleep(100);
        assert(!strcmp(atomic_load(&posted),"End of bounded run"));
        assert(g3_finish_render_graph() && drains==1);
        assert(!g3_finish_render_graph() && drains==1);
    }
    g3_mobile_log("fixture stop observed");
    // Test the live log before exit/implicit stdio cleanup.
    for (;;) pause();
}

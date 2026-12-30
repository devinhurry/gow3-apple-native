// SPDX-License-Identifier: GPL-2.0-or-later
// Submit real PM4 DMA_DATA packets between two Metal 4 blits. Both VAs
// alias one test file in the Play VM. No game image is required.
#import "Dma.h"
extern void dropDmaMapping(uintptr_t address);
static bool dropAfterStore;
static int storeAndRetire(const G3DmaPlan *plan) {
    int ok=runtime_memory_execute_dma(plan);
    if (ok && dropAfterStore) {
        dropDmaMapping(plan->transfer.destination);
        dropAfterStore=false;
    }
    return ok;
}
#define runtime_memory_execute_dma storeAndRetire
#import "RenderGraphDma.h"
#undef runtime_memory_execute_dma
#import "RenderGraphEvents.h"
#import "RenderGraphLog.h"
#import "QueueOrder.h"
#include <assert.h>
#include <stdlib.h>

extern void computeMemory(uint8_t **,uint8_t **);
extern void computeInvalidate(void);
extern int32_t g3_submit(uint32_t,const uint32_t **,const uint32_t *,const uint32_t **,const uint32_t *);
extern int32_t g3_submit_done(void);

static G3RenderGraph graph;
static G3MetalReplay *replay;
static unsigned waits;
_Thread_local bool g3PS4ComputeEncoderOpen;
struct G3RenderGraph *gow3_ios_render_graph(void) { return graph.mode ? &graph : NULL; }
int gow3_ios_stopping(void) { return 0; }
uint32_t g3FlipProgress(void) { abort(); }
int g3WaitForFlipProgress(uint32_t observed) { abort(); }
_Noreturn void gow3_ios_missing(const char *reason) { abort(); }
unsigned gow3_ios_slot(uintptr_t address) { abort(); }
int gow3_ios_draw(const G3Draw *draw) { abort(); }
int gow3_ios_checked_pair(uint64_t vs,uint64_t ps) { abort(); }
int gow3_ios_release(G3Release event) { abort(); }
int gow3_ios_query(uintptr_t address,int predicate) { abort(); }
void gow3_ios_eop(void) { abort(); }
uint64_t runtime_read_tsc(void) { abort(); }
uint64_t runtime_tsc_frequency(void) { abort(); }

int gow3_ios_flush(int mode) { @autoreleasepool {
    if (mode==G3_FRAME_START) return 1;
    assert(mode==G3_DMA_WAIT || mode==G3_SEAL);
    if (graph.mode) {
        G3RGPlan plan;
        assert(g3RGPlanOperation(&graph,G3RGFlush,NULL,&plan) && g3RGCommit(&graph,&plan,NULL));
    }
    if (mode==G3_DMA_WAIT) {
        assert([replay submit:YES reason:G3DmaWait error:NULL]);
        if (graph.mode) graph.dmaWait=graph.sequence;
        ++waits;
    } else if (graph.mode) {
        assert(g3RGPacketsComplete(&graph) && g3RGJobComplete(&graph,0));
        graph.stats.jobs++;
    }
    return 1;
} }

int gow3_ios_dma(G3Dma transfer) { @autoreleasepool {
    return g3PerformDma(&graph,replay,transfer);
} }

static void blit(id<MTLBuffer> src,NSUInteger from,id<MTLBuffer> dst,NSUInteger to,NSUInteger bytes) {
    assert([replay begin:NULL]);
    [replay.residency addAllocation:src];
    [replay.residency addAllocation:dst];
    id<MTL4ComputeCommandEncoder> encoder=[replay.commands computeCommandEncoder];
    assert(encoder);
    orderedCompute(encoder);
    [encoder copyFromBuffer:src sourceOffset:from toBuffer:dst destinationOffset:to size:bytes];
    [encoder endEncoding];
    [replay encoded:@[src,dst]];
}

static void packet(uint32_t *p,uintptr_t dst,uintptr_t src,unsigned bytes,uint32_t value) {
    p[0]=0xc0055000;
    p[1]=src ? 0 : 2u<<29;
    p[2]=src ? (uint32_t)src : value;
    p[3]=src>>32;
    p[4]=(uint32_t)dst;
    p[5]=dst>>32;
    p[6]=bytes;
}

static void reject(uintptr_t dst,uintptr_t src,BOOL waited) {
    G3RenderGraph bad={.mode=G3RGStrict};
    G3RGPlan p;
    assert(g3RGPlanOperation(&bad,G3RGFlush,NULL,&p) && g3RGCommit(&bad,&p,NULL));
    if (waited) bad.dmaWait=bad.sequence;
    assert(g3RGPacketBegin(&bad,1,0,0x50,false,G3RGPredicateOff,0,false));
    uint8_t before[32];
    memcpy(before,(const void *)dst,sizeof before);
    assert(!g3PerformDma(&bad,replay,(G3Dma){src,dst,sizeof before,0,false}));
    assert(bad.failed && bad.sequence==1 && !bad.stats.kinds[G3RGDma] && !bad.stats.dmaNative);
    assert(!memcmp(before,(const void *)dst,sizeof before));
}

int main(int argc,char **argv) { @autoreleasepool {
    assert(argc==2);
    graph.mode=atoi(argv[1]);
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    assert([device supportsFamily:MTLGPUFamilyMetal4]);
    replay=[[G3MetalReplay alloc] initWithDevice:device queue:[device newMTL4CommandQueue] error:NULL];
    assert(replay);
    uint8_t *a,*b;
    computeMemory(&a,&b);
    enum { Size=8192, Output=32768, Input=16384 };
    id<MTLBuffer> mapped=[device newBufferWithBytesNoCopy:a length:512*1024
                           options:MTLResourceStorageModeShared deallocator:nil];
    id<MTLBuffer> source=[device newBufferWithLength:Size options:MTLResourceStorageModeShared];
    id<MTLBuffer> result=[device newBufferWithLength:Size options:MTLResourceStorageModeShared];
    assert(mapped && source && result);
    for (unsigned i=0;i<Size;i++) ((uint8_t *)source.contents)[i]=(uint8_t)(i*79u+(i>>7));
    uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
    assert([replay track:@"dest" kind:G3ImageRange address:x+Output bytes:Size]);
    assert([replay track:@"after" kind:G3ImageRange address:x+Output+Size bytes:32]);
    assert([replay track:@"private" kind:G3TargetRange address:x+65536 bytes:64]);
    // The source does not exist until the first DMA wait submits this blit.
    blit(source,0,mapped,Input,Size);
    uint32_t *p=(uint32_t *)(a+128*1024);
    packet(p,y+Output,x+Input,Size,0);
    packet(p+7,x+Output+13,y+Output,4097,0);
    packet(p+14,y+Output+5000,x+Output+5007,2053,0);
    packet(p+21,x+Output+7200,0,8,0x8fdc4352);
    packet(p+28,y+Output+7208,x+Output+7200,4,0);
    packet(p+35,x+Output+7213,0,12,0x4263acde);
    packet(p+42,0,0,0,0);
    const uint32_t *words=p;
    uint32_t size=49*4;
    assert(!g3_submit(1,&words,&size,NULL,NULL) && !g3_submit_done());
    assert(!g3_submit(0,NULL,NULL,NULL,NULL) && waits==7);
    assert(![replay valid:@"dest"] && [replay valid:@"after"]);
    uint8_t expected[Size];
    memcpy(expected,source.contents,Size);
    memmove(expected+13,expected,4097);
    memmove(expected+5000,expected+5007,2053);
    for (unsigned j=0;j<3;j++) {
        uint32_t first=0x8fdc4352,last=0x4263acde;
        memcpy(expected+7200+4*j,&first,4);
        memcpy(expected+7213+4*j,&last,4);
    }
    assert(!memcmp(expected,b+Output,Size));
    blit(mapped,Output,result,0,Size);
    assert([replay submit:YES error:NULL] && !memcmp(expected,result.contents,Size));
    if (graph.mode) {
        assert(graph.stats.kinds[G3RGDma]==6 && graph.stats.dmaFills==2);
        assert(graph.packets.dma==7 && graph.packets.emptyDma==1);
        assert(graph.stats.dmaDirect==(g3RGExecuting(graph.mode) ? 2 : 0));
        G3RGPublications queue={0};
        assert(g3RGDrained(&graph,&queue));
        char receipt[G3RGReceiptBytes];
        assert(g3RGReceipt(receipt,sizeof receipt,&graph,0,true));
        puts(receipt);
    }
    reject(y+Output,x+Input,NO);
    reject(y+Output,x+65536,YES);
    reject(y+65536,x+Input,YES);
    G3DmaPlan stale={.generation=runtime_memory_metal_generation(),
        .transfer={x+Input,y+Output,Size,0,false},.sourcePhysical=Input,
        .destinationPhysical=Output,.path=G3DmaDirect};
    G3DmaPlan bad=stale;
    ++bad.destinationPhysical;
    assert(!runtime_memory_execute_dma(&bad));
    bad=stale;
    bad.sourcePhysical=Output+8;
    assert(!runtime_memory_execute_dma(&bad));
    computeInvalidate();
    assert(!runtime_memory_execute_dma(&stale) && !memcmp(expected,b+Output,Size));
    // Lose the destination VA immediately after the real VM store. Only
    // the original physical span should be invalidated, never its neighbor.
    G3RenderGraph retired={.mode=G3RGStrict};
    G3RGPlan flush;
    assert(g3RGPlanOperation(&retired,G3RGFlush,NULL,&flush) && g3RGCommit(&retired,&flush,NULL));
    retired.dmaWait=retired.sequence;
    assert(g3RGPacketBegin(&retired,2,0,0x50,false,G3RGPredicateOff,0,false));
    assert([replay track:@"retired" kind:G3ImageRange address:x+Output bytes:Size]);
    assert([replay valid:@"retired"] && [replay valid:@"after"]);
    dropAfterStore=YES;
    assert(g3PerformDma(&retired,replay,(G3Dma){x+Input,y+Output,Size,0,false}));
    assert(!dropAfterStore && g3RGPacketEnd(&retired) && g3RGJobComplete(&retired,0));
    assert(!memcmp(a+Output,source.contents,Size));
    assert(![replay valid:@"retired"] && [replay valid:@"after"]);
    puts("PASS: Metal 4 producer, PM4 DMA, alias invalidation and Metal 4 consumer");
    return 0;
} }

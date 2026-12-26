// SPDX-License-Identifier: GPL-2.0-or-later
// Mac adapter for seedds/nxnative nvn_rec.h. See third_party/nxnative/README.md.
// A single PM4 producer snapshots the Metal calls. Mutable guest memory is
// still read on the original path. Only Metal execution moves to rec_thread.
#pragma once
#include <objc/runtime.h>
#include <stdio.h>
#include <stdarg.h>

static __attribute__((noreturn,format(printf,1,2))) void g3RecordFatal(const char *fmt,...) {
    va_list args;
    va_start(args,fmt);
    vfprintf(stderr,fmt,args);
    va_end(args);
    fputc('\n',stderr);
    abort();
}
#define MDIE g3RecordFatal
#define MLOG(fmt,...) fprintf(stderr,"Metal 4 " fmt "\n",##__VA_ARGS__)
#include "third_party/nxnative/dm/gfx/nvn/rec_types.inc"
#undef MLOG

// The PS4 queue owns the real command buffer, allocator, events and feedback.
// A terminal note follows each real submission. Only teardown drains the worker.
static _Atomic int g_rx_drain, g_rx_held;
static _Atomic bool g3RecordClaimed;
static bool g3RecFailed, g3RecStats;
static unsigned g3AllocatedBlocks;
enum { G3MaxBlocks=16, G3DispatchThreads=0x10000, G3CopyAll, G3OptimizeTexture };
static _Atomic uint64_t g3RecCPU, g3RecWait, g3RecCalls, g3RecDrains, g3RecStalls;

#include "MetalBatches.h"
#include "third_party/nxnative/dm/gfx/nvn/rec_exec.inc"
#include "third_party/nxnative/dm/gfx/nvn/rx_ready.inc"
#include "third_party/nxnative/dm/gfx/nvn/rx_end.inc"
    case G3OptimizeTexture:
        [(id<MTL4ComputeCommandEncoder>)e optimizeContentsForGPUAccess:rec_id(a[0])];
        break;
    case G3CopyAll:
        [(id<MTL4ComputeCommandEncoder>)e copyFromTexture:rec_id(a[0]) toTexture:rec_id(a[1])];
        break;
    case G3DispatchThreads:
        [(id<MTL4ComputeCommandEncoder>)e dispatchThreads:MTLSizeMake(a[0],a[1],a[2])
            threadsPerThreadgroup:MTLSizeMake(a[3],a[4],a[5])];
        break;
#include "third_party/nxnative/dm/gfx/nvn/rec_calls.inc"

static inline void g3ExecuteRecorded(const rec_t *r) {
    rec_exec(r);
    if ((r->op==RO_RE_BEGIN || r->op==RO_CE_BEGIN) && !g_rx_enc) g3RecFailed=true;
}

#define rec_exec g3ExecuteRecorded
#if TARGET_OS_OSX
// Keep nxnative's storage and the pass-boundary flush threshold intact.
// Hand full chunks to the encoder sooner during long runs of Mac draws.
enum { G3PublishCalls=768 };
_Static_assert(G3PublishCalls<=REC_BLK,"published chunk must fit the recorder block");
#ifdef G3_RECORD_TEST
static _Atomic unsigned g3LargestChunk;
unsigned g3TestLargestChunk(void) { return atomic_load(&g3LargestChunk); }
#endif
#endif
#include "third_party/nxnative/dm/gfx/nvn/rec_worker.inc"
#if TARGET_OS_OSX && defined(G3_RECORD_TEST)
        if ((unsigned)b->n>atomic_load(&g3LargestChunk)) atomic_store(&g3LargestChunk,b->n);
#endif
        uint64_t cpu=g3RecStats ? clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) : 0;
        if (g3RecStats) g3RecCalls+=b->n;
        // Keep upstream's autorelease pool and execution order per block.
#include "third_party/nxnative/dm/gfx/nvn/rec_execute.inc"
        if (g3RecStats) g3RecCPU+=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-cpu;
// The slow allocation path and fast append path must agree on fullness.
#if TARGET_OS_OSX
#define REC_BLK G3PublishCalls
#endif
#include "third_party/nxnative/dm/gfx/nvn/rec_blocks.inc"
#undef rec_exec
        // Bound producer lead even if a single guest job never seals. Only
        // the slow path takes this mutex. The worker broadcasts on idle.
        if (!g_rb_free && g3AllocatedBlocks==G3MaxBlocks) {
            if (g3RecStats) ++g3RecStalls;
            while (!g_rb_free) pthread_cond_wait(&g_rb_idle,&g_rb_mu);
        }
        if (!g_rb_free) ++g3AllocatedBlocks;
#define ws_on() (g3RecStats)
#define ws_t0() (g3RecStats ? clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) : 0)
#define ws_put(kind,start,blocked) do { ++g3RecDrains; if (blocked) g3RecWait+=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)-(start); } while (0)
#include "third_party/nxnative/dm/gfx/nvn/rec_producer.inc"
#if TARGET_OS_OSX
#undef REC_BLK
#endif
#undef ws_put
#undef ws_t0
#undef ws_on
#include "third_party/nxnative/dm/gfx/nvn/rec_proxy.inc"
// Keep NVN's recorded RO_COMMIT path. GNM's synchronous path lives in
// MetalReplay and retains the queue's original feedback and fence ownership.
#define ubc_head() 0
#include "third_party/nxnative/dm/gfx/nvn/rx_submit.inc"
    MDIE("expected a Metal 4 command buffer stand-in");
}
#undef ubc_head

static void g3RecordClose(id proxy,MTL4CommitOptions *options,int mode) {
    rec_cb_block(proxy,^(id<MTL4CommandBuffer> cb) {
        if (!cb || g_rx_enc) g3RecFailed=true;
        if (!g_rx_enc) [cb endCommandBuffer];
    });
    rec_commit(proxy,options,mode);
}

static void g3RecordSegment(id proxy,MTL4CommitOptions *options,BOOL copy,
                            id<MTL4CommandBuffer> next,id<MTL4CommandAllocator> allocator,
                            id<MTLResidencySet> set,id<MTLResidencySet> arena) {
    g3RecordClose(proxy,options,copy ? REC_CMT_NOW : REC_CMT_SEG);
    rec_publish();
    // Successive buffers share a Metal allocator. It cannot begin the next
    // buffer on the producer while rec_thread is still ending the last one.
    rec_cb_block(proxy,^(id<MTL4CommandBuffer> unused) {
        (void)unused;
        g_rx_cb=next;
        [next beginCommandBufferWithAllocator:allocator];
        os_unfair_lock_lock(&g_res_commit_mu);
        [next useResidencySet:g3RealSet(set)];
        [next useResidencySet:g3RealSet(arena)];
        os_unfair_lock_unlock(&g_res_commit_mu);
    });
}

static BOOL g3RecordTerminal(id proxy,MTL4CommitOptions *options,uint64_t sequence) {
    g3RecordClose(proxy,options,REC_CMT_NOW);
    // nxnative sub_commit_wait. Wait for actual submission before the
    // producer signals the guest timeline or another queue reads this frame.
    rec_t *r=rec_put(RO_NOTE,0);
    r->a[0]=(uintptr_t)&g_sub_cmt;
    r->a[1]=sequence;
    uint64_t start=g3RecStats ? clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) : 0;
    rec_publish();
    rec_note_wait(&g_sub_cmt,sequence);
    if (g3RecStats) { ++g3RecDrains; g3RecWait+=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)-start; }
    return !g3RecFailed;
}

#undef MDIE

// The PS4 depth conversion uses exact grids, including partial edge groups.
@implementation DmRecEnc (G3Grid)
- (void)optimizeContentsForGPUAccess:(id)texture {
    rec_t *r=rec_put(G3OptimizeTexture,1);
    r->a[0]=rec_obj(texture);
}
- (void)copyFromTexture:(id)source toTexture:(id)destination {
    rec_t *r=rec_put(G3CopyAll,2);
    r->a[0]=rec_obj(source); r->a[1]=rec_obj(destination);
}
- (void)dispatchThreads:(MTLSize)n threadsPerThreadgroup:(MTLSize)t {
    rec_t *r=rec_put(G3DispatchThreads,0);
    r->a[0]=n.width; r->a[1]=n.height; r->a[2]=n.depth;
    r->a[3]=t.width; r->a[4]=t.height; r->a[5]=t.depth;
}
@end

@implementation DmRecCB (G3Residency)
- (void)useResidencySet:(id<MTLResidencySet>)set {
    rec_cb_block(self,^(id<MTL4CommandBuffer> cb) { [cb useResidencySet:g3RealSet(set)]; });
}
@end

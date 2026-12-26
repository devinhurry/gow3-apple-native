// SPDX-License-Identifier: GPL-2.0-or-later
// nxnative's producer/consumer scheduler. See third_party/nxnative/README.md.
// A replay generation is the outer limit of a batch. No pending PM4 action
// (ZPASS, EOP, readback, query or flip) may be carried into the next one.
#pragma once
#include <os/lock.h>
#include "third_party/nxnative/dm/gfx/nvn/rx_res_op.inc"

// One producer per set. As in res_q_put, keep additions alive without
// mutating a set while the encode thread applies it in queue.commit.
// Only the commit path needs the shared lock. Reuse the allocation vector.
static void *realloc_or_die(void *p,size_t n,const char *tag) {
    void *out=realloc(p,n);
    if (!out) MDIE("out of memory for %s",tag);
    return out;
}
@interface G3QueuedSet : NSObject {
@public
    id<MTLResidencySet> real;
    res_op *ops;
    size_t used,capacity;
#if TARGET_OS_OSX
    // Entries borrow their identity from the retained pending operations.
    // A collision only causes another add, never a missing allocation.
    const void *pendingAdds[256];
#endif
}
@end
static void g3SetPut(G3QueuedSet *s,id<MTLAllocation> obj,int adding);
#define g_res_q s->ops
#define g_res_qn s->used
#define g_res_qcap s->capacity
#define res_q_put(r,add) g3SetPut(G3QueuedSet *s,r,add)
#include "third_party/nxnative/dm/gfx/nvn/rx_res_put.inc"
#undef res_q_put
#undef g_res_qcap
#undef g_res_qn
#undef g_res_q

@implementation G3QueuedSet
static inline unsigned g3AllocationSlot(id<MTLAllocation> r) {
    uintptr_t bits=(uintptr_t)(__bridge void *)r;
    return ((bits>>4)^(bits>>12))&255;
}
- (void)addAllocation:(id<MTLAllocation>)r {
#if TARGET_OS_OSX
    unsigned i=g3AllocationSlot(r);
    if (r && pendingAdds[i]==(__bridge void *)r) return;
    pendingAdds[i]=(__bridge void *)r;
#endif
    g3SetPut(self,r,1);
}
- (void)removeAllocation:(id<MTLAllocation>)r {
#if TARGET_OS_OSX
    pendingAdds[g3AllocationSlot(r)]=NULL;
#endif
    g3SetPut(self,r,0);
}
- (void)discardPending {
    res_op *q=ops;
    size_t n=used;
    used=0;
#if TARGET_OS_OSX
    memset(pendingAdds,0,sizeof pendingAdds);
#endif
#include "third_party/nxnative/dm/gfx/nvn/rx_res_drop.inc"
}
- (void)removeAllAllocations {
    [self discardPending];
    os_unfair_lock_lock(&g_res_commit_mu);
    [real removeAllAllocations];
    [real commit];
    os_unfair_lock_unlock(&g_res_commit_mu);
}
- (void)commit {
    if (!used) return;
    res_op *q=ops;
    size_t n=used;
    id<MTLResidencySet> g_res=real;
    os_unfair_lock_lock(&g_res_commit_mu);
#include "third_party/nxnative/dm/gfx/nvn/rx_res_apply.inc"
    os_unfair_lock_unlock(&g_res_commit_mu);
    [self discardPending];
}
- (void)dealloc { [self discardPending]; free(ops); }
@end
static id<MTLResidencySet> g3PendingSet(id<MTLResidencySet> set) {
    G3QueuedSet *s=[G3QueuedSet new];
    s->real=set;
    return (id)s;
}
static id<MTLResidencySet> g3RealSet(id<MTLResidencySet> set) {
    return [set isKindOfClass:G3QueuedSet.class] ? ((G3QueuedSet *)set)->real : set;
}

// GNM allocation writes are synchronous. No NVN shadow-copy queue.
// A held segment has no guest callback. Its only effects are GPU stats
// and failure reporting, both measured exactly once per physical commit.
typedef MTL4CommitOptions DmCommitFB;
static id<MTL4CommandQueue> g_q4;
static _Atomic uint64_t g_sub_cmt;
static bool g3MergeEnabled;
static uint64_t g3Buffers,g3Commits,g3Held;
static int rx_merge_on(void) { return g3MergeEnabled; }
#include "third_party/nxnative/dm/gfx/nvn/rec_note.inc"
#include "third_party/nxnative/dm/gfx/nvn/rx_types.inc"
static const uint64_t hold=0;
#include "third_party/nxnative/dm/gfx/nvn/rx_progress.inc"
#include "third_party/nxnative/dm/gfx/nvn/rx_cut.inc"
#include "third_party/nxnative/dm/gfx/nvn/rx_pending.inc"

#include "third_party/nxnative/dm/gfx/nvn/rx_commit.inc"
    // Only a terminal buffer may own a timeline callback. Never fabricate
    // GPU times for individual members using a commit-wide feedback span.
    MTL4CommitOptions *options=cur ? own : g_rx_fb[n-1];
    for (int i=0;i<n;i++) {
        buffers[i]=g_rx_held_cb[i];
        g_rx_held_cb[i]=nil;
        g_rx_fb[i]=nil;
    }
    if (cur) buffers[n]=g_rx_cb;
#include "third_party/nxnative/dm/gfx/nvn/rx_seal.inc"
    if (ubc) MDIE("unexpected asynchronous GNM upload");
    if (!g3RecFailed) {
        if (!g3CommitMetal4(g_q4,buffers,(NSUInteger)cnt,options,YES,NULL,^{
                os_unfair_lock_lock(&g_res_commit_mu);
            },^{
                rx_mark_locked();
                if (g3RecStats) { g3Buffers+=cnt; ++g3Commits; g3Held+=n; }
                os_unfair_lock_unlock(&g_res_commit_mu);
            })) g3RecFailed=true;
    }
#include "third_party/nxnative/dm/gfx/nvn/rx_retire.inc"

#ifdef G3_RECORD_TEST
// Observe published segments without waking the worker or flushing it.
bool g3TestPublished(uint64_t *buffers,uint64_t *held) {
    if (atomic_load_explicit(&g_rx_queued,memory_order_acquire)) return false;
    os_unfair_lock_lock(&g_res_commit_mu);
    *buffers=g3Buffers; *held=g3Held;
    os_unfair_lock_unlock(&g_res_commit_mu);
    return true;
}
#endif

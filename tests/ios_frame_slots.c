// SPDX-License-Identifier: GPL-2.0-or-later
#include "FrameSlots.h"
#include <assert.h>
#include <pthread.h>
#include <sched.h>

static G3FGAvailability pool;
static _Atomic unsigned start, done;
static bool woke;
enum { rounds=20000 };

static void *feedback(void *unused) {
    (void)unused;
    for (unsigned n=1;n<=rounds;n++) {
        while (atomic_load(&start)<n) sched_yield();
        if (n&1) sched_yield();
        woke=g3ReturnFGSlot(&pool,0);
        atomic_store(&done,n);
    }
    return NULL;
}

int main(void) {
    atomic_init(&pool.state,G3FGFree);
    for (int i=0;i<G3FGSlots;i++) assert(g3TakeFGSlot(&pool,false)==i);
    assert(g3TakeFGSlot(&pool,false)<0);
    assert(!g3ReturnFGSlot(&pool,2));
    assert(g3TakeFGSlot(&pool,true)==2);
    assert(g3TakeFGSlot(&pool,true)<0);
    assert(g3TakeFGSlot(&pool,true)<0);
    assert(g3ReturnFGSlot(&pool,1));
    assert(!g3ReturnFGSlot(&pool,2));
    assert(g3TakeFGSlot(&pool,true)==1);
    assert(g3TakeFGSlot(&pool,true)==2);
    assert(g3TakeFGSlot(&pool,true)<0);
    assert(g3ReturnFGSlot(&pool,0));
    assert(g3TakeFGSlot(&pool,true)==0);

    // Exactly one of immediate acquisition and release notification wins.
    pthread_t worker;
    assert(!pthread_create(&worker,NULL,feedback,NULL));
    for (unsigned n=1;n<=rounds;n++) {
        atomic_store(&start,n);
        if (!(n&1)) sched_yield();
        int slot=g3TakeFGSlot(&pool,true);
        while (atomic_load(&done)<n) sched_yield();
        assert(woke==(slot<0));
        if (slot<0) slot=g3TakeFGSlot(&pool,true);
        assert(slot==0 && !atomic_load(&pool.state));
    }
    assert(!pthread_join(worker,NULL));
    for (int i=0;i<G3FGSlots;i++) assert(!g3ReturnFGSlot(&pool,i));
    assert(atomic_load(&pool.state)==G3FGFree);
    return 0;
}

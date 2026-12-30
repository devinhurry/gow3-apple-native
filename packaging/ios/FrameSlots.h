// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

// One admission path (serialized by the ring monitor), arbitrary GPU
// completion threads. Arm the wakeup in the same CAS that observed no slot.
enum { G3FGSlots=3, G3FGWaiting=1u<<G3FGSlots, G3FGFree=G3FGWaiting-1 };
typedef struct { _Atomic unsigned state; } G3FGAvailability;

static inline int g3TakeFGSlot(G3FGAvailability *pool, bool notify) {
    unsigned old=atomic_load(&pool->state);
    for (;;) {
        unsigned freeBits=old&G3FGFree;
        if (!freeBits && !notify) return -1;
        unsigned next=freeBits ? freeBits&(freeBits-1) : G3FGWaiting;
        if (atomic_compare_exchange_weak(&pool->state,&old,next))
            return freeBits ? __builtin_ctz(freeBits) : -1;
    }
}

static inline bool g3ReturnFGSlot(G3FGAvailability *pool, unsigned index) {
    if (index>=G3FGSlots) abort();
    unsigned bit=1u<<index;
    unsigned old=atomic_fetch_or(&pool->state,bit);
    if (old&bit) abort();
    return old==G3FGWaiting;
}

// VideoOut owns the third texture for its next write. Hold metadata only,
// never a reference to storage that could have become writable again.
typedef struct {
    uint64_t ticket;
    double time;
    bool reset, interpolate;
} G3FGInput;

typedef struct {
    G3FGInput items[2];
    unsigned count;
} G3FGPending;

static inline void g3PopFGInput(G3FGPending *fifo) {
    if (!fifo->count) abort();
    if (--fifo->count) fifo->items[0]=fifo->items[1];
}

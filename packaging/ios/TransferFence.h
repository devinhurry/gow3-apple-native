// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>

// Only the serial PM4 reader owns the range. The ordered completion action
// publishes the phase, never consults the VA table or waits for the producer.
enum { G3PixelsQueued, G3PixelsWriting, G3PixelsDone };
typedef struct {
    uint64_t physical, length, sequence;
    void *owner;
    bool (*wait)(void *,uint64_t);
    atomic_uint phase;
} G3PixelFence;

G3PixelFence *g3PixelScope(G3PixelFence *fence);
bool g3PixelFinish(void);
bool g3PixelWindow(uint64_t physical,size_t size);
bool g3PixelForward(void);
G3PixelFence *g3PixelDestination(uintptr_t address,size_t size,uint64_t generation);

// The caller has proved the map immutable, pair-aligned and in range.
// Both the synchronous VA and the retained physical window publish the
// same pairs with release ordering. Never copy the right edge padding.
static inline void g3StorePixelPairs(uint8_t *dst,const uint32_t *map,unsigned width,unsigned height,
                                     const uint8_t *pixels,size_t pitch) {
    for (unsigned y=0;y<height;y++) {
        const uint8_t *row=pixels+y*pitch;
        for (unsigned x=0;x<width;x+=2) {
            uint64_t value;
            memcpy(&value,row+4*x,8);
            __atomic_store_n((uint64_t *)(dst+map[x]),value,__ATOMIC_RELEASE);
        }
        map+=width;
    }
}

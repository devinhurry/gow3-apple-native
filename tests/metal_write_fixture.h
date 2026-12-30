// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "MetalReplay.h"
#include <assert.h>

extern int runtime_memory_metal_window(uintptr_t,uint64_t,uint64_t *,uint64_t *);

// Standalone material and surface tests inject an already-completed CPU
// write. Live DMA uses the physical range captured before the actual store.
static inline void injectGuestWrite(G3MetalReplay *replay,uintptr_t address,uint64_t bytes) {
    uint64_t lo,capacity;
    int fd=runtime_memory_metal_window(address,bytes,&lo,&capacity);
    assert(fd>=0 && lo<=capacity && bytes<=capacity-lo);
    [replay invalidatePhysical:lo bytes:bytes cause:G3ColorDMA];
}

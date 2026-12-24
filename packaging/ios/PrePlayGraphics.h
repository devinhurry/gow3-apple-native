// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
static inline unsigned g3PrePlayCap(unsigned value) { return value==30 ? 30 : 0; }
static inline unsigned g3PrePlayOutput(unsigned width) { return width==960 || width==1280 ? width : 0; }
static inline unsigned g3PrePlayOutputHeight(unsigned width) { return g3PrePlayOutput(width)*9/16; }
static inline uint64_t g3PrePlayPresentDelay(uint64_t last,uint64_t now,unsigned selected) {
    unsigned cap=g3PrePlayCap(selected);
    if(!cap || !last || now<last) return 0;
    // Round up so the requested maximum cannot be exceeded.
    const uint64_t interval=(1000000000ull+cap-1)/cap;
    return now-last<interval ? interval-(now-last) : 0;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
// The ADR's admitted descriptor is base-console tile mode 14, BGRA8, 2x.
// Its existing proof assumes 128x64 macro tiles. A local 540p candidate
// permits only the verified single padding case, not arbitrary pitches.
static inline size_t g3DualColorBytes(unsigned w,unsigned h,unsigned pitch,bool local540) {
    if(!w || !h || w>4096 || h>4096) return 0;
    if(pitch!=w && !(local540 && w==960 && h==540 && pitch==1024)) return 0;
    if(local540 && w==960 && h==540 && pitch!=1024) return 0;
    return (size_t)pitch*((h+63u)&~63u)*8u;
}

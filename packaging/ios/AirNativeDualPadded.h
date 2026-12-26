// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 32-bit BGRA * 2 samples, legacy tile 14. The checked stock tiler
// independently gives 128×64 macro tiles for these parameters. Only the
// explicit observed SRD pitch may be used; never borrow the VideoOut pitch.
static inline size_t g3AirDualPaddedCandidate(unsigned width,unsigned height,
    unsigned actualPitch,unsigned expectedObservedPitch,uint64_t sourceVM,uint64_t sourceOwner,
    uint64_t requiredSecond,uint64_t secondVM,uint64_t secondOwner) {
    if (width!=1680 || height!=720 ||
        (expectedObservedPitch!=1680 && expectedObservedPitch!=1792) ||
        actualPitch!=expectedObservedPitch || !requiredSecond) return 0;
    const uint64_t required=(uint64_t)((actualPitch+127u)&~127u)*((height+63u)&~63u)*8u;
    if (sourceVM<required || sourceOwner<required ||
        secondVM<requiredSecond || secondOwner<requiredSecond) return 0;
    return (size_t)required;
}

#if G3_AIR_NATIVE_DUAL_PADDED_PROOF
enum { G3_AIR_DUAL_PADDED_SOURCE=11010048, G3_AIR_DUAL_PADDED_CB=5505024 };
bool g3AirNativeDualLease(uintptr_t,uintptr_t,uintptr_t,void *);
#endif

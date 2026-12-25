// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

/* Exact return site of the sealed CUSA01740 720 profile, corresponding to
 * the f_1ea540+0x2538 sample. Never use this offset for another profile. */
static inline int g3OpeningDispatchSelected(uint64_t base, uint64_t next, unsigned frame) {
    return next>=base && next-base==UINT64_C(0x1ea777) && frame>=850 && frame<=1000;
}

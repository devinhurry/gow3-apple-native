// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

void g3_queue_pad_swipe(uint8_t x, uint8_t y);
void g3_clear_pad_swipe(void);

// One stroke, not a stream of moves. The game can poll more than once per
// frame, or the whole stroke can fall between two polls.
typedef struct {
    uint32_t startedMS;
    uint8_t x, y;
    bool active, seen;
} G3PadSwipe;

static inline bool g3_pad_swipe_live(G3PadSwipe swipe, uint32_t nowMS) {
    // Cover one 24 Hz frame. Allow a late first poll, but never replay an
    // old swipe after a stall. Unsigned subtraction also handles clock wrap.
    return swipe.active && nowMS-swipe.startedMS < (swipe.seen ? 50u : 120u);
}

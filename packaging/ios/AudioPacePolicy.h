// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>

// Preserve the legacy sawtooth controller when an empty queue accepted a
// filler. An unavailable queue must not accelerate the guest's PS4 clock.
static inline int g3AudioPaceLevel(int queued,int bytes,bool acceptedFiller) {
    return queued>=bytes ? queued : acceptedFiller ? 2*bytes : -1;
}

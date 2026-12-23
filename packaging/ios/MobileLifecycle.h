// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <TargetConditionals.h>
#include <stdbool.h>
#include <stdint.h>

#if TARGET_OS_IOS || defined(G3_MOBILE_TEST)
typedef struct {
    bool active;
    uint64_t generation, firstFrame;
    unsigned gpuPending;
} G3MobileState;

// UIKit changes state; these never execute a Metal command or wait for GPU.
bool g3_mobile_set_active(bool active);
G3MobileState g3_mobile_state(void);
uint64_t g3_mobile_active_ns(void);

// Only background workers may wait. A ticket admits one batch and stays
// outstanding until actual GPU feedback (including failed feedback).
void g3_mobile_wait_active(void);
bool g3_mobile_begin_gpu(bool wait, uint64_t *generation);
void g3_mobile_end_gpu(void);
void g3_mobile_presented(uint64_t generation);
#endif

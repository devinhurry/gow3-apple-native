// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { G3RumbleOff, G3RumblePhone, G3RumbleController } G3RumbleTarget;
typedef struct {
    G3RumbleTarget target;
    float intensity, sharpness;
    uint64_t deadline;
} G3Rumble;

// The connected pad owns rumble even when it has no actuator. Match the
// desktop pad's one-second safety limit, extended by each new motor report.
static inline G3Rumble g3RumbleRequest(uint8_t large, uint8_t small, uint64_t sent,
                                      bool connected, bool padHaptics, bool phoneHaptics) {
    unsigned power = large > small ? large : small;
    if (!power || !(connected ? padHaptics : phoneHaptics)) return (G3Rumble){0};
    return (G3Rumble){connected ? G3RumbleController : G3RumblePhone,
                      power / 255.f, (float)small / power, sent + UINT64_C(1000000000)};
}

static inline double g3RumbleRemaining(G3Rumble request, uint64_t now) {
    return request.deadline > now ? (request.deadline - now) / 1e9 : 0;
}

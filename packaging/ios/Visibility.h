// SPDX-License-Identifier: GPL-2.0-or-later
// Ordered ZPASS aggregation adapted from ps4-native-mac OcclEventDone;
// see third_party/ps4-native-mac/occlusion.inc and its README for the pin.
#pragma once
#include <stddef.h>
#include <stdint.h>

// One instance per GPU queue, owned until every queued completion has retired.
// Only that queue's serialized completion actions may access `total`: the
// submit worker must not read, reset, or free it while actions can run.
typedef struct {
    uint64_t total;
} G3Visibility;

typedef int (*G3VisibilityWrite)(uintptr_t address, const void *bytes, uint64_t length);

// Call once in the queue's ordered post-GPU action for each completed pass or
// interval. `samples` and its owning Metal buffer must remain alive until this
// action finishes. Each value is a distinct, zero-initialized Metal visibility
// slot written by the GPU. The caller only includes draws for which counting
// was enabled. There is no per-draw allocation or lock here.
static inline int g3VisibilityAdd(G3Visibility *visibility, const uint64_t *samples, size_t count) {
    if (!visibility || (count && !samples)) return 0;
    uint64_t total = visibility->total;
    for (size_t i = 0; i < count; ++i) total += samples[i];
    visibility->total = total;
    return 1;
}

// The event address is the begin OR end word of backend 0. Other backends'
// matching words are 16 bytes apart; never overwrite their partner words.
// Exposing this validation lets the producer reject malformed events before
// scheduling one, although mappings can still change before completion.
static inline int g3VisibilityEventValid(uintptr_t address, unsigned backends) {
    if (!address || (address & 7u) || !backends || backends > 16) return 0;
    const uintptr_t span = ((uintptr_t)backends - 1u) * 16u + 8u;
    return address <= UINTPTR_MAX - span;
}

// Enqueue this as an ordered completion AFTER all preceding interval-add
// actions and BEFORE dependent label/interrupt actions. It writes the running
// backend-0 count with bit 63 set, and valid zero counts for other backends.
// `write` must synchronously copy its input and return nonzero on success.
// A failed write is terminal: previous backend words may already be visible;
// return failure to G3Timeline and do not retry the event or run later actions.
static inline int g3VisibilityEvent(G3Visibility *visibility, uintptr_t address,
                                    unsigned backends, G3VisibilityWrite write) {
    if (!visibility || !write || !g3VisibilityEventValid(address, backends)) return 0;
    const uint64_t valid = UINT64_C(1) << 63;
    for (unsigned i = 0; i < backends; ++i) {
        const uint64_t value = valid | (i ? 0 : visibility->total & ~valid);
        if (!write(address + (uintptr_t)i * 16u, &value, sizeof(value))) return 0;
    }
    return 1;
}

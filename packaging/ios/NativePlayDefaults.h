// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#define G3_NATIVE_PLAY_TEXTURE_DEFAULT "exact-color"
#define G3_NATIVE_PLAY_PASS_SPLIT "64"
#define G3_NATIVE_PLAY_CP_QOS "1"

// Install before Replay initializes nxnative's process-cached split policy.
// This applies to all normal Play hosts and preserves launch overrides.
static inline bool g3InstallNativePlayPassDefault(void) {
    return setenv("DM_NVN_PASS_SPLIT",G3_NATIVE_PLAY_PASS_SPLIT,0)==0;
}

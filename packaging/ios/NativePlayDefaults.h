// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <TargetConditionals.h>
#include <stdbool.h>
#include <stdlib.h>

#define G3_NATIVE_PLAY_TEXTURE_DEFAULT "exact-color"
#define G3_NATIVE_PLAY_PASS_SPLIT "64"
#define G3_NATIVE_PLAY_CP_QOS "1"

#if TARGET_OS_IOS || defined(G3_NATIVE_DEFAULTS_TEST)
// Invoke once in the mobile Play app adapter, before UIKit can construct
// the screen and Replay caches the split. Never replace launch overrides.
// The caller logs failures, leaving normal capability/legacy fallback.
static inline bool g3InstallMobilePlayDefaults(void) {
    const bool texture=setenv("G3_TEXTURE_USAGE",G3_NATIVE_PLAY_TEXTURE_DEFAULT,0)==0;
    const bool split=setenv("DM_NVN_PASS_SPLIT",G3_NATIVE_PLAY_PASS_SPLIT,0)==0;
    const bool qos=setenv("PS4_GNM_CP_QOS",G3_NATIVE_PLAY_CP_QOS,0)==0;
    return texture && split && qos;
}

#endif

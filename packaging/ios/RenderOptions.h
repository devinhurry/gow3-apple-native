// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Recommended GPU working set, not installed system memory.
#define G3ReplayMidBudget (10ull << 30)
#define G3ReplayLargeBudget (12ull << 30)

// All app environment sources (including the iOS allowlisted env.txt keys)
// are established before Screen/Replay initialize. Never poll them on a draw.
typedef struct {
    bool profile, strictWaits, uniformSnapshots, uniformRequested;
    bool recordRequested, merge, batchQueries, optimizeMaterials, exactQueries, traceQueries;
    const char *budgetPct, *budgetMB, *windowIdle, *textureMB, *textureKeep;
} G3RenderOptions;

// Malformed supplied text has the same semantics as absent. Exact 0/1
// matches the iPhone Documents parser and avoids presence-only surprises.
static inline int g3SwitchValue(const char *value) {
    return !value ? -1 : !strcmp(value,"0") ? 0 : !strcmp(value,"1") ? 1 : -1;
}
static inline bool g3RenderSwitch(const char *key,bool fallback) {
    const int choice=g3SwitchValue(getenv(key));
    return choice<0 ? fallback : choice!=0;
}
static inline bool g3RenderFlag(const char *key) { return g3RenderSwitch(key,false); }

static inline bool g3OneSampleRequested(const char *value,bool pinnedTwoSample) {
    return !pinnedTwoSample && g3SwitchValue(value)==1;
}
static inline bool g3RenderIntegerFlag(const char *key) {
    const char *v=getenv(key);
    return v && strtol(v,NULL,10)!=0;
}
static inline G3RenderOptions g3ReadRenderOptions(uint64_t workingSet) {
    const char *uniform=getenv("G3_UNIFORM_SNAPSHOTS");
    const char *record=getenv("DM_NVN_ENC_THREAD");
    const char *merge=getenv("DM_NVN_SUB_MERGE");
    return (G3RenderOptions){
        .profile=g3RenderFlag("G3_METAL_STATS"),
        .strictWaits=g3RenderFlag("G3_STRICT_WAITS"),
        .uniformSnapshots=uniform ? !strcmp(uniform,"1") : workingSet>=G3ReplayMidBudget,
        .uniformRequested=uniform!=NULL,
        .recordRequested=!record || strtol(record,NULL,10)>0,
        .merge=merge && strcmp(merge,"0"),
        .batchQueries=g3RenderIntegerFlag("G3_BATCH_QUERY_POST"),
        .optimizeMaterials=g3RenderIntegerFlag("G3_OPTIMIZE_MATERIALS"),
        .exactQueries=g3RenderIntegerFlag("G3_EXACT_QUERY_SPANS"),
        .traceQueries=g3RenderIntegerFlag("G3_TRACE_QUERY_SPANS"),
        .budgetPct=getenv("PS4_GNM_GPU_BUDGET_PCT"), .budgetMB=getenv("PS4_GNM_GPU_BUDGET_MB"),
        .windowIdle=getenv("PS4_GNM_GPU_WINDOW_IDLE_S"), .textureMB=getenv("PS4_GNM_TEX_CACHE_MB"),
        .textureKeep=getenv("PS4_GNM_TEX_KEEP_MS"),
    };
}

// SPDX-License-Identifier: GPL-2.0-or-later
// Mac surface lookup: nxnative's unmodified pointer-key map owns one strong
// reference per address. The serial replay producer is the only accessor.
#pragma once
#import <Metal/Metal.h>
#include "third_party/nxnative/dm/gfx/nvn/nvn_hmap.h"

typedef nvn_hmap G3SurfaceMap;

static inline void g3SurfaceMapRelease(void *value) { CFRelease(value); }

static inline void g3SurfaceMapDestroy(G3SurfaceMap *map) {
    nvn_hm_clear(map,g3SurfaceMapRelease);
    free(map->keys);
    free(map->vals);
    *map=(G3SurfaceMap){0};
}

static inline void g3SurfaceMapReset(G3SurfaceMap *map) {
    g3SurfaceMapDestroy(map);
    nvn_hm_init(map,sizeof(uintptr_t));
}

static inline id<MTLTexture> g3SurfaceMapGet(const G3SurfaceMap *map,uintptr_t address) {
    return (__bridge id<MTLTexture>)nvn_hm_get(map,&address);
}

static inline void g3SurfaceMapPut(G3SurfaceMap *map,uintptr_t address,id<MTLTexture> texture) {
    void *old=texture ? nvn_hm_put(map,&address,(__bridge_retained void *)texture) : nvn_hm_del(map,&address);
    if (old) CFRelease(old);
}

// Source adapted from nxnative own_rename_locked: publishing a preflighted
// existing slot must not insert, rehash, allocate, or walk a changing map.
static inline void g3SurfaceMapReplaceSlot(G3SurfaceMap *map,uint32_t index,id<MTLTexture> replacement) {
    void *old=map->vals[index];
    map->vals[index]=(__bridge_retained void *)replacement;
    CFRelease(old);
}

// SPDX-License-Identifier: GPL-2.0-or-later
// Adapter for ps4-native-mac HandleDmaData, see third_party/ps4-native-mac.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uintptr_t source,destination;
    uint32_t size,value;
    bool fill;
} G3Dma;

typedef enum { G3DmaNone, G3DmaFill, G3DmaDirect, G3DmaSnapshot } G3DmaPath;
typedef struct {
    G3Dma transfer;
    uint64_t generation,sourcePhysical,destinationPhysical;
    G3DmaPath path;
} G3DmaPlan;

#ifdef __cplusplus
extern "C"
#endif
int runtime_memory_execute_dma(const G3DmaPlan *plan);

// All Play CPU windows refer to the same physical pool. Virtual addresses
// alone cannot establish whether the source needs a snapshot.
static inline G3DmaPath g3DmaPath(G3Dma t,uint64_t src,uint64_t dst,bool direct) {
    if (!t.size || t.size>0x1fffffu || !t.destination || t.size>UINTPTR_MAX-t.destination ||
        t.size>UINT64_MAX-dst) return G3DmaNone;
    if (t.fill) return !t.source && !(t.size&3) ? G3DmaFill : G3DmaNone;
    if (!t.source || t.size>UINTPTR_MAX-t.source || t.size>UINT64_MAX-src) return G3DmaNone;
    return direct && (src+t.size<=dst || dst+t.size<=src) ? G3DmaDirect : G3DmaSnapshot;
}

static inline bool g3DecodeDma(const uint32_t *p,unsigned count,G3Dma *result) {
    if (!p || count!=6 || !result) return false;
#include "third_party/ps4-native-mac/dma_decode.inc"
    // No GDS, register, address hold or endian conversion in the memory path.
    if (dst_gds || src_gds || sas || das || dst_sel==2 || p[3]==0x3022c ||
        (cmd&0xb3c00000u) || (src_sel==2 && (n&3))) return false;
    if (n && (!dst || dst>UINTPTR_MAX-n ||
              (src_sel!=2 && (!src || src>UINTPTR_MAX-n)))) return false;
    *result=(G3Dma){src_sel==2 ? 0 : src,dst,n,p[1],src_sel==2};
    return true;
}

// Both mappings are pinned. sp is either a disjoint source or a complete
// snapshot. Keep the original release stores for aligned labels.
static inline void g3ApplyDma(const G3Dma *op,uint8_t *d,const uint8_t *sp) {
    uint32_t n=op->size;
    const bool dst_gds=false;
    if (op->fill) {
        const uint32_t p[]={0,op->value};
#include "third_party/ps4-native-mac/dma_fill.inc"
        return;
    }
#include "third_party/ps4-native-mac/dma_copy.inc"
}

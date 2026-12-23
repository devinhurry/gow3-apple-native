// SPDX-License-Identifier: GPL-2.0-or-later
// ps4-native-mac 40062a1, ps4_gnm_draw.mm:12305-12313,12587-12599 and
// ps4_gnm_backend_metal4.mm:933-941. GNM draws use signed baseVertex when
// indexed, unsigned vertexStart otherwise. A different count is invalid
// if it would reference bytes beyond any bound guest vertex descriptor.
#pragma once
#include <stdint.h>
#include <stddef.h>

static inline unsigned g3VertexSlot(unsigned attribute) {
    // SPIRV-Cross stores buffer sizes in slot 25. Clip adjustment uses 28.
    static const uint8_t slots[12]={16,17,18,19,20,21,22,23,24,26,27,29};
    return slots[attribute];
}

typedef struct { uint32_t vertex,instance; } G3DrawOffsets;

static inline G3DrawOffsets g3DrawOffsets(uint32_t offset,const uint32_t *ud,int vertex,int instance) {
    if (!offset && vertex>=0 && vertex<16) offset=ud[vertex];
    return (G3DrawOffsets){offset,instance>=0 && instance<16 ? ud[instance] : 0};
}

static inline int g3LastVertex(const void *indices,uint32_t size,uint32_t count,uint32_t offset,uint32_t *last) {
    if (!count || !last) return 0;
    int64_t end;
    if (indices) {
        if (size!=2 && size!=4) return 0;
        uint32_t hi=0,lo=UINT32_MAX;
        for (uint32_t i=0;i<count;i++) {
            uint32_t index=size==2 ? ((const uint16_t *)indices)[i] : ((const uint32_t *)indices)[i];
            if (index>hi) hi=index;
            if (index<lo) lo=index;
        }
        if ((int64_t)lo+(int32_t)offset<0) return 0;
        end=(int64_t)hi+(int32_t)offset;
    } else end=(int64_t)offset+count-1;
    if (end>=0x100000) return 0;
    *last=(uint32_t)end;
    return 1;
}

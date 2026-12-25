// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    unsigned pitch,tiles,format,attrib,mask,depth,db_info,db_pitch_rows,stencil_info;
    bool color,color2,depth_read,depth_write;
} G3Air1680Draw;
// The caller owns the full validated PM4 register shadow. Keep presence
// only; no guest addresses, mutating callbacks, or assumptions about width.
static inline G3Air1680Draw g3Air1680Draw(const uint32_t c[static 0x328]) {
    return (G3Air1680Draw){
        .pitch=((c[0x319]&2047u)+1)*8u,.tiles=((c[0x31a]&0x3fffffu)+1)*64u,
        .format=c[0x31c],.attrib=c[0x31d],.mask=c[0x8e],.depth=c[0x200],
        .db_info=c[0x10],.db_pitch_rows=c[0x16],.stencil_info=c[0x11],
        .color=c[0x318]!=0,.color2=c[0x327]!=0,
        .depth_read=c[0x12]!=0 || c[0x13]!=0,.depth_write=c[0x14]!=0 || c[0x15]!=0
    };
}

typedef struct {unsigned width,height,pitch,format; bool has_source,known_encoding;} G3Air1680Source;
static inline G3Air1680Source g3Air1680Source(const uint32_t s[static 0x15]) {
    const uint32_t *t=s+0x10;  // Same stock texture location as the dual route.
    return (G3Air1680Source){
        .width=(t[2]&0x3fff)+1,.height=((t[2]>>14)&0x3fff)+1,
        .pitch=((t[4]>>13)&0x3fff)+1,.format=t[1]>>20,
        .has_source=t[0] || (t[1]&0xff),
        .known_encoding=(t[1]>>20)==0x24a && t[3]==0xe4e10f2e,
    };
}

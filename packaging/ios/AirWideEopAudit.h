// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    unsigned packet_dwords,event_type,event_index,source,interrupt;
    bool complete,release_shape,address_present,address_aligned;
} G3AirEopAudit;
/* length includes the PM4 header. Do not inspect unavailable payload DWORDs
 * and never retain the guest address or opaque EOP value in the audit. */
static inline G3AirEopAudit g3AirEopAudit(unsigned opcode,unsigned length,const uint32_t *p) {
    G3AirEopAudit a={.packet_dwords=length};
    if(opcode!=0x47 || length!=6 || !p)return a;
    a.complete=true;
    a.event_type=p[0]&63;
    a.event_index=(p[0]>>8)&15;
    a.source=p[2]>>29;
    a.interrupt=(p[2]>>24)&3;
    a.release_shape=a.interrupt!=3 && (a.interrupt!=1 || !a.source) && a.source<=4;
    a.address_present=p[1] || (p[2]&0xffff);
    a.address_aligned=!(p[1]&7);
    return a;
}
#if G3_AIR_WIDE_NEXT_BOUNDARY
void g3AirEopAuditPacket(G3AirEopAudit audit,uint64_t epoch);
#endif

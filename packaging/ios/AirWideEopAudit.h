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
typedef enum {G3AirLabelUnknown,G3AirLabelStale,G3AirLabelAbsent,G3AirLabelReadOnly,
              G3AirLabelScanoutOverlap,G3AirLabelMappedUnproven} G3AirLabelProof;
static inline bool g3AirEopExactShape(G3AirEopAudit a) {
    return a.complete && a.packet_dwords==6 && a.event_type==4 && a.event_index==5 &&
           a.source==1 && a.interrupt==2 && a.release_shape && a.address_present && a.address_aligned;
}
static inline bool g3AirBlankExact(int handle,int slot,int mode,bool active,bool drained,uint64_t e,uint64_t current) {
    return handle==1 && slot==-1 && mode==1 && active && drained && e && !(e&1) && current==e;
}
static inline bool g3AirEopEligible(G3AirEopAudit a,bool active,bool drained,uint64_t e,uint64_t current) {
    return g3AirEopExactShape(a) && active && drained && e && !(e&1) && current==e;
}
typedef struct { unsigned mapping, protection, owner_type, owner_count; } G3AirLabelOwner;
static inline void g3AirObserveOwner(G3AirLabelOwner *owner,bool used,uint64_t loc,uint64_t start,uint64_t size,unsigned type) {
    if(!owner || !used || loc<start || loc-start>size || size-(loc-start)<4)return;
    if(++owner->owner_count==1)owner->owner_type=type;
    else owner->owner_type=0;
}
#if G3_AIR_WIDE_NEXT_BOUNDARY
void g3AirEopAuditPacket(G3AirEopAudit audit,uint64_t epoch,uintptr_t label);
G3AirLabelProof g3AirEopLabelProof(uintptr_t label,const uintptr_t slots[3],uint64_t epoch,G3AirLabelOwner *owner);
#endif

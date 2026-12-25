// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/AirWideEopAudit.h"
#include <assert.h>
int main(void) {
    uint32_t p[5]={0x62f,0x1000,0x21000001,0xdeadbeef,0x1234};
    const uint32_t empty[1]={0};
    assert(!g3AirEopAudit(0x47,5,empty).complete);
    assert(!g3AirEopAudit(0x48,6,empty).complete);
    assert(!g3AirEopAudit(0x47,6,0).complete);
    G3AirEopAudit a=g3AirEopAudit(0x47,6,p);
    assert(a.complete && a.event_type==0x2f && a.event_index==6 &&
           a.source==1 && a.interrupt==1 && !a.release_shape && a.address_present && a.address_aligned);
    p[2]=0x82000001;
    assert(g3AirEopAudit(0x47,6,p).release_shape);
    p[2]=0xa2000001;
    assert(!g3AirEopAudit(0x47,6,p).release_shape);
    p[1]=1;
    assert(!g3AirEopAudit(0x47,6,p).address_aligned);
    return 0;
}

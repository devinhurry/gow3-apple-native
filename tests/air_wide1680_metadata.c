// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/AirWide1680Metadata.h"
#include "../packaging/ios/AirWideEopAudit.h"
#include <assert.h>
int main(void) {
    uint32_t c[0x400]={0};
    G3Air1680Draw x=g3Air1680Draw(c);
    assert(x.pitch==8 && x.tiles==64 && !x.color && !x.color2 && !x.depth_read && !x.depth_write);
    c[0x319]=223; c[0x31a]=42; c[0x318]=9; c[0x327]=8;
    c[0x13]=12; c[0x15]=17; c[0x200]=0x135; c[0x31d]=0x101;
    x=g3Air1680Draw(c);
    assert(x.pitch==1792 && x.tiles==2752 && x.color && x.color2 && x.depth_read && x.depth_write);
    assert(x.depth==0x135 && x.attrib==0x101);
    uint32_t s[0x400]={0},*t=s+0x10;
    assert(!g3Air1680Source(s).has_source && !g3Air1680Source(s).known_encoding);
    t[0]=1;t[1]=0x24a<<20;t[2]=(719u<<14)|1679u;t[3]=0xe4e10f2e;t[4]=1791u<<13;
    G3Air1680Source src=g3Air1680Source(s);
    assert(src.has_source && src.known_encoding && src.width==1680 && src.height==720 && src.pitch==1792);
    t[3]=0;assert(!g3Air1680Source(s).known_encoding);
    uint32_t p[5]={0x123,8,0x41000000,0,0};
    assert(!g3AirEopAudit(0x47,5,p).complete && !g3AirEopAudit(0x48,6,p).complete);
    G3AirEopAudit a=g3AirEopAudit(0x47,6,p);
    assert(a.complete && a.event_type==35 && a.source==2 && a.interrupt==1);
    assert(!g3AirEopExactShape(a)); // 1560's prior case is not assumed.
}

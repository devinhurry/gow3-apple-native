// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/DisplayFPS.h"
#include "../packaging/ios/GameFPS.h"
#include <assert.h>
int main(void) {
    G3DisplayFPS s={0};
    G3FPSSample render={100,10.0};
    assert(g3DisplayFPSIssue(&s).number==0 && g3DisplayFPSRate(&s,11.0)<0);
    assert(g3GameFPS(&render,160,11.0)==60.0); // default render-only metric unchanged
    g3DisplayFPSReset(&s,true);
    for(int i=0;i<30;++i) {
        double time=11.005+i/30.0;
        const G3DisplayTicket a=g3DisplayFPSIssue(&s);
        assert(!g3DisplayFPSRecord(&s,a,0) && !g3DisplayFPSRecord(&s,a,NAN));
        assert(g3DisplayFPSRecord(&s,a,time));
        assert(!g3DisplayFPSRecord(&s,a,time)); // repeat of same ticket
        assert(!g3DisplayFPSRecord(&s,g3DisplayFPSIssue(&s),time)); // same visible instant
        (void)g3DisplayFPSIssue(&s); // skipped/no callback
    }
    assert(fabs(g3DisplayFPSRate(&s,12.0)-30)<1.e-8);
    assert(g3GameFPS(&render,220,12.0)==60.0);
    assert(g3VideoOutSize(960,540)==((uint64_t)960<<32|540)); // output/drawable size independent
    assert(g3DisplayFPSRate(&s,12.4)<0); // stale no fake 30
    G3DisplayTicket background=g3DisplayFPSIssue(&s);
    g3DisplayFPSReset(&s,false);
    assert(!g3DisplayFPSRecord(&s,background,12.5));
    g3DisplayFPSReset(&s,true);
    assert(!g3DisplayFPSRecord(&s,background,13.0));
    G3DisplayTicket a=g3DisplayFPSIssue(&s),b=g3DisplayFPSIssue(&s);
    uint64_t out=g3VideoOutSize(1920,1080), oldOut=g3VideoOutSize(2560,1440);
    assert(g3DisplayFPSRecordDrawable(&s,b,13.5,out));
    assert(g3DisplayFPSRecordDrawable(&s,a,13.0,oldOut)); // old callback doesn't replace newer drawable
    assert(s.drawableSize==out && s.drawableShown==13.5);
    assert(!g3DisplayFPSRecordDrawable(&s,b,13.5,oldOut) && s.drawableSize==out);
    const double slower=g3DisplayFPSRate(&s,13.51);
    assert(fabs(slower-2.)<1.e-8); // real presents, not the requested cap
    G3DisplayTicket old=g3DisplayFPSIssue(&s);
    g3DisplayFPSReset(&s,true); // rotation/layer resize
    assert(!g3DisplayFPSRecordDrawable(&s,old,14.0,oldOut));
    assert(!s.drawableSize && !s.drawableShown);
    const G3DisplayTicket final=g3DisplayFPSIssue(&s);
    assert(g3DisplayFPSRecord(&s,final,14.1) && g3DisplayFPSRate(&s,14.1)<0);
    for(unsigned i=0;i<=G3DisplayHistory;i++) (void)g3DisplayFPSIssue(&s);
    assert(!g3DisplayFPSRecord(&s,final,14.2)); // out-of-window duplicate cannot restore obsolete data
}

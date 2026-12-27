// SPDX-License-Identifier: GPL-2.0-or-later
#include "MacPlayTiming.h"
#include <assert.h>
#include <math.h>

int main(void) {
    assert(g3MacFPSLimit(NULL)==0 && g3MacFPSLimit("0")==0 && g3MacFPSLimit("60")==60);
    assert(g3MacFPSLimit("")<0 && g3MacFPSLimit("60fps")<0 && g3MacFPSLimit("70")<0);
    assert(g3MacFPSLimit("24")==24 && g3MacFPSLimit("30")==30 && g3MacFPSLimit("40")==40);
    assert(g3MacFPSLimit("48")==48 && g3MacFPSLimit("80")==80 && g3MacFPSLimit("120")==120);
    assert(g3MacFPSLimit("060")<0 && g3MacFPSLimit("1200")<0);
    assert(g3MacCanUnlock(80,1,true,1,0) && g3MacCanUnlock(120,1,true,1,0));
    assert(!g3MacCanUnlock(40,1,true,1,0) && !g3MacCanUnlock(120,2,true,1,0));
    assert(g3MacCanUnlock(0,1,true,1,0));
    assert(!g3MacCanUnlock(60,1,true,1,0));
    assert(!g3MacCanUnlock(0,2,true,1,0));
    assert(!g3MacCanUnlock(0,1,false,1,0));
    assert(!g3MacCanUnlock(0,1,true,1,2));
    assert(!g3MacCanUnlock(0,1,true,250000001,1));
    assert(g3MacCanUnlock(0,1,true,250000002,1));

    G3MacClock clock={0};
    const float original=1.0f/59.94f;
    const int hz[]={30,60,90,120,144,240};
    for (unsigned i=0;i<sizeof hz/sizeof *hz;++i) {
        assert(g3MacVariableStep(&clock,original,0.001,false)==original);
        double sum=0;
        for (int j=0;j<hz[i];++j) sum+=g3MacVariableStep(&clock,original,1.0/hz[i],true);
        assert(fabs(sum-1.0)<1e-6);
    }
    // A pause or a guest-capped stall must not spill into the next step.
    assert(!g3MacVariableStep(&clock,0,0.01,true));
    assert(g3MacVariableStep(&clock,original,0.008,true)==0.008f);
    assert(g3MacVariableStep(&clock,original,0.024,true)==0.016f);
    assert(g3MacVariableStep(&clock,original,0.008,true)==0.016f);
    assert(g3MacVariableStep(&clock,original,0.100,true)==original);
    assert(g3MacVariableStep(&clock,original,0.012,true)==0.012f);
    assert(g3MacVariableStep(&clock,original,-1,true)==original && !clock.previous);
}

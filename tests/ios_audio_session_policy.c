// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/AudioSessionPolicy.h"
#include <assert.h>
int main(void) {
    G3AudioIntent s={0};
    assert(g3AudioSetScene(&s,true) && !g3AudioWantsOutput(s));
    assert(g3AudioSetPlaying(&s,true) && g3AudioWantsOutput(s));
    uint64_t play=s.revision;
    assert(g3AudioInterrupt(&s,true,false) && !g3AudioWantsOutput(s) && s.revision>play);
    assert(!g3AudioInterrupt(&s,true,false));
    assert(g3AudioInterrupt(&s,false,false) && !g3AudioWantsOutput(s));
    assert(!g3AudioSetScene(&s,true) && !g3AudioWantsOutput(s)); // unchanged scene doesn't override shouldResume
    assert(g3AudioSetScene(&s,false) && !g3AudioWantsOutput(s));
    assert(g3AudioSetScene(&s,true) && g3AudioWantsOutput(s));
    assert(g3AudioInterrupt(&s,true,false));
    assert(g3AudioSetScene(&s,false));
    assert(g3AudioInterrupt(&s,false,true) && !g3AudioWantsOutput(s)); // don't activate in background
    assert(g3AudioSetScene(&s,true) && g3AudioWantsOutput(s));
    assert(g3AudioInterrupt(&s,true,false));
    assert(g3AudioSetScene(&s,false));
    assert(g3AudioSetScene(&s,true) && g3AudioWantsOutput(s)); // no ended notice
    assert(!g3AudioInterrupt(&s,false,false) && g3AudioWantsOutput(s)); // delayed ended notice
    s.mediaLost=true; assert(!g3AudioWantsOutput(s));
    assert(g3AudioSetScene(&s,false) && g3AudioSetScene(&s,true) && !g3AudioWantsOutput(s));
    s.mediaLost=false; assert(g3AudioWantsOutput(s));
    assert(g3AudioSetPlaying(&s,false) && !g3AudioWantsOutput(s));
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/AudioSessionPolicy.h"
#include "../packaging/ios/AudioPacePolicy.h"
#include <assert.h>
int main(void) {
    G3AudioIntent s={0};
    assert(g3AudioSetScene(&s,true) && !g3AudioWantsOutput(s));
    assert(g3AudioSetPlaying(&s,true) && g3AudioWantsOutput(s));
    uint64_t play=s.revision;
    assert(g3AudioInterrupt(&s,true,false) && !g3AudioWantsOutput(s) && s.revision>play);
    assert(!g3AudioInterrupt(&s,true,false));
    assert(g3AudioSetScene(&s,false) && g3AudioSetScene(&s,true));
    assert(!g3AudioWantsOutput(s) && g3AudioCanResume(s)); // no automatic recovery
    assert(g3AudioResumeExplicit(&s) && !g3AudioWantsOutput(s) && s.resumeProbe);
    g3AudioCompleteProbe(&s,false); // real interruption can deny activation
    assert(s.interrupted && !s.resumeProbe && !g3AudioWantsOutput(s) && g3AudioCanResume(s));
    assert(g3AudioInterrupt(&s,false,false) && !g3AudioWantsOutput(s));
    assert(g3AudioSetScene(&s,false) && g3AudioSetScene(&s,true) && !g3AudioWantsOutput(s));
    assert(g3AudioResumeExplicit(&s) && !g3AudioWantsOutput(s));
    g3AudioCompleteProbe(&s,true);
    assert(g3AudioWantsOutput(s));
    assert(g3AudioInterrupt(&s,true,false) && g3AudioSetScene(&s,false));
    assert(g3AudioInterrupt(&s,false,true) && !g3AudioWantsOutput(s)); // don't activate in background
    assert(g3AudioSetScene(&s,true) && g3AudioWantsOutput(s));
    assert(!g3AudioInterrupt(&s,false,false)); // duplicate end cannot create an artificial hold
    assert(g3AudioHold(&s) && !g3AudioWantsOutput(s)); // privacy route hold
    assert(g3AudioInterrupt(&s,true,false) && g3AudioInterrupt(&s,false,true) && !g3AudioWantsOutput(s));
    s.mediaLost=true; assert(!g3AudioResumeExplicit(&s));
    s.mediaLost=false; assert(!g3AudioWantsOutput(s) && g3AudioResumeExplicit(&s));
    g3AudioCompleteProbe(&s,true); assert(g3AudioWantsOutput(s));
    assert(g3AudioInterrupt(&s,true,false) && g3AudioSetScene(&s,false) && g3AudioSetScene(&s,true));
    assert(!g3AudioWantsOutput(s) && g3AudioResumeExplicit(&s));
    g3AudioCompleteProbe(&s,true); assert(!s.interrupted && g3AudioWantsOutput(s)); // genuinely lost Ended
    assert(g3AudioHold(&s) && g3AudioResumeExplicit(&s) && g3AudioHold(&s));
    g3AudioCompleteProbe(&s,true); // stale successful activation must not clear a new privacy hold
    assert(s.held && !g3AudioWantsOutput(s));
    assert(g3AudioSetPlaying(&s,false) && !g3AudioWantsOutput(s));
    assert(g3AudioPaceLevel(0,1024,true)==2048);  // legacy successful filler is cadence-neutral
    assert(g3AudioPaceLevel(0,1024,false)==-1);  // parked/failure resets instead of accelerating
    assert(g3AudioPaceLevel(3072,1024,false)==3072); // actual healthy backlog unchanged
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// One main-queue writer. A new generation cancels stale activation retries.
typedef struct { bool scene,playing,interrupted,held,mediaLost,resumeProbe; uint64_t revision; } G3AudioIntent;
static inline bool g3AudioWantsOutput(G3AudioIntent s) {
    return s.scene && s.playing && !s.interrupted && !s.held && !s.mediaLost;
}
static inline bool g3AudioSetScene(G3AudioIntent *s,bool active) {
    if(s->scene==active) return false;
    s->scene=active;
    if(!active) s->resumeProbe=false;
    ++s->revision; return true;
}
static inline bool g3AudioSetPlaying(G3AudioIntent *s,bool playing) {
    if(s->playing==playing) return false;
    s->playing=playing;
    if(!playing) s->resumeProbe=false;
    if(playing && !s->interrupted) s->held=false;
    ++s->revision; return true;
}
static inline bool g3AudioInterrupt(G3AudioIntent *s,bool began,bool shouldResume) {
    s->resumeProbe=false;
    if(began) {
        if(s->interrupted) return false;
        s->interrupted=true;
    } else {
        if(!s->interrupted) return false;
        s->interrupted=false;
        if(!shouldResume) s->held=true; // Never clear an independent private-route/media hold.
    }
    ++s->revision; return true;
}

static inline bool g3AudioCanResume(G3AudioIntent s) {
    return s.scene && s.playing && (s.held || s.interrupted) && !s.mediaLost && !s.resumeProbe;
}
static inline bool g3AudioResumeExplicit(G3AudioIntent *s) {
    if(!g3AudioCanResume(*s)) return false;
    s->resumeProbe=true;
    ++s->revision; return true;
}
static inline void g3AudioCompleteProbe(G3AudioIntent *s,bool activated) {
    if(!s->resumeProbe) return;
    s->resumeProbe=false;
    if(activated) { s->held=false; s->interrupted=false; }
}
static inline bool g3AudioHold(G3AudioIntent *s) {
    if(!s->playing || (s->held && !s->resumeProbe)) return false;
    s->held=true; s->resumeProbe=false;
    ++s->revision; return true;
}

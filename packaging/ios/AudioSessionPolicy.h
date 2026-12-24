// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// One main-queue writer. A new generation cancels stale activation retries.
typedef struct { bool scene,playing,interrupted,held,mediaLost; uint64_t revision; } G3AudioIntent;
static inline bool g3AudioWantsOutput(G3AudioIntent s) {
    return s.scene && s.playing && !s.interrupted && !s.held && !s.mediaLost;
}
static inline bool g3AudioSetScene(G3AudioIntent *s,bool active) {
    if(s->scene==active) return false;
    s->scene=active;
    if(active) { s->interrupted=false; s->held=false; } // explicit foreground entry can recover a lost end notice
    ++s->revision; return true;
}
static inline bool g3AudioSetPlaying(G3AudioIntent *s,bool playing) {
    if(s->playing==playing) return false;
    s->playing=playing;
    if(playing && !s->interrupted) s->held=false;
    ++s->revision; return true;
}
static inline bool g3AudioInterrupt(G3AudioIntent *s,bool began,bool shouldResume) {
    if(began) {
        if(s->interrupted) return false;
        s->interrupted=true;
    } else {
        if(!s->interrupted) return false; // delayed end after a fresh foreground
        s->interrupted=false; s->held=!shouldResume;
    }
    ++s->revision; return true;
}

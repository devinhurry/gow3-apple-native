// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { G3OpeningUnknown, G3OpeningConfirmed, G3OpeningConflict } G3OpeningQualification;
typedef enum {
    G3OpeningFileOpen, G3OpeningFileRead, G3OpeningFileClose,
    G3OpeningDecoderCreate, G3OpeningDecoderDelete, G3OpeningMenuActivated
} G3OpeningEvent;
typedef struct {
    uint64_t file, decoder, last;
    unsigned activeDecoders;
    bool read, closed, deleted, menu, conflict;
} G3OpeningLifetime;

static inline G3OpeningQualification g3_opening_qualification(G3OpeningLifetime *w) {
    if(w->conflict) return G3OpeningConflict;
    return w->file && w->read && w->closed && w->decoder && w->deleted && w->menu
        ? G3OpeningConfirmed : G3OpeningUnknown;
}

/* "MenuActivated" must come from a uniquely identified guest/rendered menu
 * event. Packet shape, a pad receipt, a loading wait, or a timer cannot emit it. */
static inline G3OpeningQualification g3_opening_observe(G3OpeningLifetime *w,G3OpeningEvent e,
                                                         uint64_t sequence,uint64_t ticket) {
    if(!sequence || sequence<=w->last || !ticket) w->conflict=true;
    if(w->conflict) return G3OpeningConflict;
    w->last=sequence;
    switch(e) {
    case G3OpeningFileOpen:
        if(w->file || w->activeDecoders) w->conflict=true;
        else w->file=ticket;
        break;
    case G3OpeningFileRead:
        if(w->file!=ticket || w->closed) w->conflict=true;
        else w->read=true;
        break;
    case G3OpeningFileClose:
        if(w->file!=ticket || w->closed) w->conflict=true;
        else w->closed=true;
        break;
    case G3OpeningDecoderCreate:
        ++w->activeDecoders;
        if(w->file && !w->closed) {
            if(w->activeDecoders!=1 || w->decoder) w->conflict=true;
            else w->decoder=ticket;
        } else if(w->decoder && !w->deleted)
            w->conflict=true;
        break;
    case G3OpeningDecoderDelete:
        if(!w->activeDecoders) w->conflict=true;
        else {
            --w->activeDecoders;
            if(w->decoder && ticket==w->decoder) {
                if(w->deleted) w->conflict=true;
                else w->deleted=true;
            } else if(w->decoder && !w->deleted) w->conflict=true;
        }
        break;
    case G3OpeningMenuActivated:
        if(!w->file || !w->read || !w->closed || !w->decoder || !w->deleted || w->activeDecoders)
            w->conflict=true;
        else w->menu=true;
        break;
    }
    return g3_opening_qualification(w);
}

#ifdef G3_SHADOW_METADATA_SCOUT
uint64_t g3OpeningLifetimeNew(G3OpeningEvent);
void g3OpeningLifetimeNote(G3OpeningEvent,uint64_t);
#endif

// SPDX-License-Identifier: GPL-2.0-or-later
// Mac headless-only scout. No draw, copy, synchronization, or pixels here.
#if G3_SHADOW_METADATA_SCOUT
#include "ShadowScoutWindow.h"
#include "ShadowScoutPredicates.h"
#include "ShadowScoutLineage.h"
#include "ShadowScoutAttachment.h"
#include "ShadowScoutSlots.h"
extern unsigned g3ShadowScoutOutput(void);
extern unsigned g3ShadowScoutCenter(void);
extern BOOL g3ShadowScoutRelative(void);
static unsigned g3ScoutRecords,g3ScoutReasonRecords,g3ScoutOrder;
static unsigned g3ScoutExactOrder;
static BOOL g3ScoutApplicationPrinted;
static unsigned g3ScoutAnchorFrame;
static __weak id<MTLTexture> g3ScoutView;
static unsigned g3ScoutSlot,g3ScoutBindings;
static unsigned g3ScoutNominationFrame,g3ScoutDynamicBindings,g3ScoutDynamicSlot;
static uintptr_t g3ScoutNomination;
static G3ShadowLineage g3ScoutLineage;
static BOOL g3ScoutDynamicPrinted,g3ScoutOwnedStore;
static unsigned g3ScoutWriterEvents,g3ScoutPasses,g3ScoutRosterCount;
static unsigned g3ScoutEffectSequence;
static unsigned g3ScoutResolveEffect;
static unsigned g3ScoutProducerEffect,g3ScoutResolveFromEffect,g3ScoutSlotRows[2];
static unsigned g3ScoutSlotSeen[2];
static __weak id<MTLTexture> g3ScoutSlot3View,g3ScoutSlot4View;
static G3ShadowStamp g3ScoutProducerStamp,g3ScoutResolveFromStamp;

static unsigned g3ScoutEffectNext(void) {
    if(g3ScoutEffectSequence==96) {
        ++g3ScoutEffectSequence;
        fprintf(stderr,"feet-effect truncated=1 completeness=unknown\n");
    }
    return g3ScoutEffectSequence<96 ? ++g3ScoutEffectSequence : 0;
}

static BOOL g3ScoutRosterNext(void) {
    if(g3ScoutRosterCount==96) {
        ++g3ScoutRosterCount;
        fprintf(stderr,"feet-roster truncated=1 roster_complete=0\n");
    }
    return g3ScoutRosterCount<96 ? ++g3ScoutRosterCount!=0 : NO;
}
static void g3ScoutWriter(const char *kind) {
    g3ScoutLineage.foreign=true;
    if(g3ScoutWriterEvents<24) {
        ++g3ScoutWriterEvents;
        fprintf(stderr,"feet-lineage-writer frame=%u order=%u kind=%s prior_application=%u lineage=rejected\n",
                g3ShadowScoutOutput(),g3ScoutOrder,kind,(unsigned)g3ScoutDynamicPrinted);
    } else if(g3ScoutWriterEvents==24) {
        ++g3ScoutWriterEvents;
        fprintf(stderr,"feet-lineage-writer truncated=1 lineage=unknown\n");
    }
}
static __weak G3Pass *g3ScoutNominatedPass;
static __weak id<MTLTexture> g3ScoutRoot,g3ScoutResolved,g3ScoutDynamicView;
static G3ShadowStamp g3ScoutStamp(G3TextureTargetStamp s) {
    return (G3ShadowStamp){s.lo,s.hi,s.map,s.content,s.lastWrite};
}

static BOOL g3ScoutActive(void) {
    const unsigned frame=g3ShadowScoutOutput(),center=g3ShadowScoutCenter();
    return center && (g3ShadowScoutRelative() ? g3_shadow_scout_in_window(frame,center) : frame==center);
}
static unsigned g3ScoutNext(void) {
    if(g3ScoutRecords==192) {
        ++g3ScoutRecords;
        fprintf(stderr,"feet-census truncated=1 coverage=unknown baseline=unknown\n");
    }
    return g3ScoutRecords<192 ? ++g3ScoutRecords : 0;
}
#endif

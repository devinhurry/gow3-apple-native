// SPDX-License-Identifier: GPL-2.0-or-later
// Mac headless-only scout. No draw, copy, synchronization, or pixels here.
#if G3_SHADOW_METADATA_SCOUT
#include "ShadowScoutWindow.h"
#include "ShadowScoutPredicates.h"
extern unsigned g3ShadowScoutOutput(void);
extern unsigned g3ShadowScoutCenter(void);
extern BOOL g3ShadowScoutRelative(void);
static unsigned g3ScoutRecords,g3ScoutReasonRecords,g3ScoutOrder;
static unsigned g3ScoutExactOrder;
static BOOL g3ScoutApplicationPrinted;
static unsigned g3ScoutAnchorFrame;
static __weak id<MTLTexture> g3ScoutView;
static unsigned g3ScoutSlot,g3ScoutBindings;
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

// SPDX-License-Identifier: GPL-2.0-or-later
// Mac headless-only scout. No draw, copy, synchronization, or pixels here.
#if G3_SHADOW_METADATA_SCOUT
extern unsigned g3ShadowScoutOutput(void);
static unsigned g3ScoutRecords;
static BOOL g3ScoutAnchored;
static __weak id<MTLTexture> g3ScoutView;
static unsigned g3ScoutSlot,g3ScoutBindings;
static BOOL g3ScoutActive(void) { return g3ShadowScoutOutput()==3920; }
static unsigned g3ScoutNext(void) {
    if(g3ScoutRecords==192) {
        ++g3ScoutRecords;
        fprintf(stderr,"feet-census truncated=1 coverage=unknown baseline=unknown\n");
    }
    return g3ScoutRecords<192 ? ++g3ScoutRecords : 0;
}
#endif

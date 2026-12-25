// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/OpeningLifetimeAudit.h"
#include <assert.h>

static G3OpeningLifetime done_with_clip(void) {
    G3OpeningLifetime w={0};
    assert(g3_opening_observe(&w,G3OpeningFileOpen,1,1)==G3OpeningUnknown);
    assert(g3_opening_observe(&w,G3OpeningDecoderCreate,2,2)==G3OpeningUnknown);
    assert(g3_opening_observe(&w,G3OpeningFileRead,3,1)==G3OpeningUnknown);
    assert(g3_opening_observe(&w,G3OpeningFileClose,4,1)==G3OpeningUnknown);
    assert(g3_opening_observe(&w,G3OpeningDecoderDelete,5,2)==G3OpeningUnknown);
    return w;
}
int main(void) {
    G3OpeningLifetime w=done_with_clip();
    assert(g3_opening_qualification(&w)==G3OpeningUnknown);
    assert(g3_opening_observe(&w,G3OpeningMenuActivated,6,6)==G3OpeningConfirmed);
    w=(G3OpeningLifetime){0};
    g3_opening_observe(&w,G3OpeningFileOpen,1,1);
    g3_opening_observe(&w,G3OpeningDecoderCreate,2,2);
    assert(g3_opening_observe(&w,G3OpeningDecoderCreate,3,3)==G3OpeningConflict);
    w=(G3OpeningLifetime){0};
    g3_opening_observe(&w,G3OpeningDecoderCreate,1,1);
    assert(g3_opening_observe(&w,G3OpeningFileOpen,2,2)==G3OpeningConflict);
    w=(G3OpeningLifetime){0};
    g3_opening_observe(&w,G3OpeningFileOpen,1,1);
    assert(g3_opening_observe(&w,G3OpeningFileOpen,2,2)==G3OpeningConflict);
    w=(G3OpeningLifetime){0};
    g3_opening_observe(&w,G3OpeningFileOpen,1,1);
    g3_opening_observe(&w,G3OpeningDecoderCreate,2,2);
    assert(g3_opening_observe(&w,G3OpeningMenuActivated,3,3)==G3OpeningConflict);
    w=done_with_clip();
    assert(g3_opening_observe(&w,G3OpeningMenuActivated,4,6)==G3OpeningConflict);
    w=(G3OpeningLifetime){0};
    g3_opening_observe(&w,G3OpeningFileOpen,1,1);
    g3_opening_observe(&w,G3OpeningDecoderCreate,2,2);
    assert(g3_opening_observe(&w,G3OpeningDecoderDelete,3,4)==G3OpeningConflict);
    return 0;
}

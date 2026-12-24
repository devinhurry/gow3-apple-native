// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// One policy for both native Play entry points. Test/benchmark builds don't
// touch the binary cache implicitly; an explicit 1 opts into their local
// archive as well. Capture-disabled replay sets the same benchmark marker.
static inline bool g3PsoArchiveRequested(void) {
    const char *choice=getenv("G3_PSO_ARCHIVE");
    if (choice) return !strcmp(choice,"1");
#if defined(GOW3_IOS_PLAY) && !defined(G3_IOS_FIRST_BATTLE)
    return getenv("G3_BENCH_NO_AUTO_CAPTURE")==NULL;
#else
    return false;
#endif
}

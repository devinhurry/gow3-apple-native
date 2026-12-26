// SPDX-License-Identifier: GPL-2.0-or-later
#include "RenderOptions.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    const uint64_t giB=1024ull*1024*1024;
    G3RenderOptions a=g3ReadRenderOptions(4*giB), b=g3ReadRenderOptions(18*giB);
    assert(!a.uniformSnapshots && b.uniformSnapshots && !a.uniformRequested && !b.uniformRequested);
    assert(a.recordRequested && !a.merge && !a.batchQueries && !a.optimizeMaterials);
    assert(!g3ReadRenderOptions(10*giB-1).uniformSnapshots);
    assert(g3ReadRenderOptions(10*giB).uniformSnapshots);
    setenv("G3_UNIFORM_SNAPSHOTS","0",1);
    assert(!g3ReadRenderOptions(10*giB).uniformSnapshots);
    setenv("G3_UNIFORM_SNAPSHOTS","1",1);
    setenv("DM_NVN_ENC_THREAD","0",1);
    setenv("DM_NVN_SUB_MERGE","1",1);
    setenv("G3_BATCH_QUERY_POST","1",1);
    setenv("G3_STRICT_WAITS","0",1);
    a=g3ReadRenderOptions(4*giB);
    assert(a.uniformRequested && a.uniformSnapshots && !a.recordRequested &&
           a.merge && a.batchQueries && !a.strictWaits);
    setenv("G3_STRICT_WAITS","1",1);
    assert(g3ReadRenderOptions(4*giB).strictWaits);
    puts("PASS: common explicit controls and budget-derived defaults");
}

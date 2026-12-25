// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/GaiaShadowSample.h"
#include <assert.h>

int main(void) {
    G3ShadowBenchArm a={.base=true,.bench=true,.pass=5,.store=true,.owner=true};
    assert(g3_shadow_bench_receiver_arm(a));
    a.pass=0; assert(!g3_shadow_bench_receiver_arm(a));
    a.pass=5; a.owner=false; assert(!g3_shadow_bench_receiver_arm(a));
    a.owner=true; a.store=false; assert(!g3_shadow_bench_receiver_arm(a));
    a.bench=false; assert(g3_shadow_bench_receiver_arm(a));
    a.base=false; assert(!g3_shadow_bench_receiver_arm(a));
    const G3GaiaShadowSample p={.x=539,.y=568,.width=1280,.height=720,.frame=6384,.observedFrame=6384,
        .slot4Producer=3,.slot3Producer=3,.slot3Resolve=5,.generation=468,.resolvedGeneration=468,
        .sourceSamples=2,.resolveSamples=1,.stencilKnown=true,.stencilRefKnown=true,
        .sameCoordinates=true,.typedSlot4=true,.typedSlot3=true,.qualifiedGround=true,
        .expectedLinearAverage=true,.sample={.1f,.3f},.resolved=.2f};
    assert(g3_gaia_shadow_sample(p)==G3GaiaSampleMaskSurvives);
    G3GaiaShadowSample q=p; q.resolved=0;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleResolveMismatch);
    q.sample[0]=q.sample[1]=0;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleEmptyAtRoot);
    q=p; q.slot3Producer=4;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    q=p; q.resolvedGeneration=470;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    q=p; q.sourceSamples=4;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    q=p; q.observedFrame=6385;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    q=p; q.stencilKnown=false;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    q=p; q.qualifiedGround=false;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    q=p; q.sample[0]=NAN;
    assert(g3_gaia_shadow_sample(q)==G3GaiaSampleUnknown);
    return 0;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/GaiaShadowSample.h"
#include "../packaging/ios/GaiaGroundLineage.h"
#include "../packaging/ios/ShadowScoutLineage.h"
#include <assert.h>

int main(void) {
    G3ShadowBenchArm a={.base=true,.bench=true,.pass=5,.store=true,.owner=true};
    assert(g3_shadow_bench_receiver_arm(a));
    a.pass=0; assert(!g3_shadow_bench_receiver_arm(a));
    a.pass=5; a.owner=false; assert(!g3_shadow_bench_receiver_arm(a));
    a.owner=true; a.store=false; assert(!g3_shadow_bench_receiver_arm(a));
    a.bench=false; assert(g3_shadow_bench_receiver_arm(a));
    a.base=false; assert(!g3_shadow_bench_receiver_arm(a));
    G3GaiaExactStore e={.canonicalRoot=35,.registeredRoot=35,.writtenRoot=35,.attachedRoot=35,.typedAttachment=true,.attachmentTransfer=G3GaiaTransferUNorm,
        .lo=0x100,.hi=0x200,.generation=468,.order=289,.versionless=true,
        .encoderColorStore=true,.noAdaptiveToken=true};
    assert(g3_gaia_exact_store(e));
    G3GaiaExactStore bad=e; bad.writtenRoot=36; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.registeredRoot=36; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.attachedRoot=36; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.typedAttachment=false; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.generation=469; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.hi=bad.lo; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.order=0; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.versionless=false; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.noAdaptiveToken=false; assert(!g3_gaia_exact_store(bad));
    bad=e; bad.encoderColorStore=false; assert(!g3_gaia_exact_store(bad));
    e.attachmentTransfer=G3GaiaTransferSRGB;
    assert(g3_gaia_exact_store(e));
    e.attachmentTransfer=G3GaiaTransferUnknown;
    assert(!g3_gaia_exact_store(e));
    G3GaiaTransferPair pair={.writer=G3GaiaTransferSRGB,.direct=G3GaiaTransferUNorm,
        .resolveInput=G3GaiaTransferUNorm,.resolveOutput=G3GaiaTransferUNorm,.resolved=G3GaiaTransferUNorm,.sameShaderR=true,.identityResolveChannels=true};
    assert(g3_gaia_linear_slots(pair));
    pair.resolveInput=G3GaiaTransferSRGB; assert(!g3_gaia_linear_slots(pair));
    pair.resolveInput=G3GaiaTransferUNorm; pair.resolved=G3GaiaTransferSRGB; assert(!g3_gaia_linear_slots(pair));
    pair.resolved=G3GaiaTransferUNorm; pair.sameShaderR=false; assert(!g3_gaia_linear_slots(pair));
    pair.sameShaderR=true; pair.identityResolveChannels=false;
    assert(!g3_gaia_accounted_slots(pair));
    pair.identityResolveChannels=true;
    pair.direct=pair.resolveInput=pair.resolveOutput=pair.resolved=G3GaiaTransferSRGB;
    assert(g3_gaia_accounted_slots(pair)); // actual shader-visible values only
    assert(!g3_gaia_linear_slots(pair));
    // Synthetic range, with the recorded even generation and submit reused.
    const G3ShadowStamp writer={0x1000,0x2000,468,0,19090};
    G3ShadowStamp atResolve=writer;
    assert(g3_shadow_stamp_equal(writer,atResolve));
    atResolve.hi=0x3000; assert(!g3_shadow_stamp_equal(writer,atResolve));
    atResolve=writer; ++atResolve.write; assert(!g3_shadow_stamp_equal(writer,atResolve));
    atResolve=writer; atResolve.mapping=470; assert(!g3_shadow_stamp_equal(writer,atResolve));
    assert(g3_gaia_after_drain_recheck(writer,true,writer,true,writer));
    assert(!g3_gaia_after_drain_recheck(writer,false,writer,true,writer));
    assert(!g3_gaia_after_drain_recheck(writer,true,writer,false,writer));
    atResolve=writer; ++atResolve.lo;
    assert(!g3_gaia_after_drain_recheck(writer,true,atResolve,true,writer));
    atResolve=writer; atResolve.version=1;
    assert(!g3_gaia_after_drain_recheck(writer,true,writer,true,atResolve));
    atResolve=writer; ++atResolve.write;
    assert(!g3_gaia_after_drain_recheck(writer,true,writer,true,atResolve));
    assert(g3_gaia_reader_frame_open(6856,6855));
    assert(!g3_gaia_reader_frame_open(6856,6856));
    assert(!g3_gaia_reader_frame_open(6856,6857));
    assert(!g3_gaia_reader_frame_open(0,0));
    const G3GaiaWorldPreview preview={7,8510};
    assert(g3_gaia_world_preview(preview,preview,6130,8520,true));
    assert(!g3_gaia_world_preview(preview,preview,6130,8520,false)); // Omega/unknown
    assert(!g3_gaia_world_preview((G3GaiaWorldPreview){6,7977},preview,6130,8520,true));
    assert(!g3_gaia_world_preview(preview,preview,8600,8601,true));
    assert(!g3_gaia_world_preview(preview,preview,6130,9231,true));
    G3GaiaGroundDraw observed={.frame=7104,.drawOrder=381,.producer=8,.resolve=16,.directVideo=true,
        .consumerTarget={.job=20,.storage=4,.write=8,.slot=1}};
    G3GaiaGroundOutput shown={.didRender=true,.actualSnapshot=true,.native720=true,
        .displayed={.job=20,.storage=4,.write=8,.slot=1,.snapshot=38}};
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundDisplayCandidate);
    observed.directVideo=false;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundIntermediate);
    observed.directVideo=true; observed.changedBeforeOutput=true;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundSuperseded);
    observed.changedBeforeOutput=false; shown.actualSnapshot=false;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundNoSnapshot);
    shown.actualSnapshot=true; shown.native720=false;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundNoSnapshot);
    shown.native720=true; ++shown.displayed.write;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundWrongWriter);
    shown.displayed.write=8; ++shown.displayed.storage;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundWrongWriter);
    shown.displayed.storage=4; shown.displayed.slot=0;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundWrongWriter);
    shown.displayed.slot=1; observed.consumerTarget.snapshot=38;
    assert(g3_gaia_ground_join(observed,shown)==G3GaiaGroundWrongWriter);
    const G3GaiaStencilFace front=g3_gaia_stencil_face(0x4004b9,0x1005f5f,0x1005f5f,false);
    const G3GaiaStencilFace back=g3_gaia_stencil_face(0x4004b9,0x1005f5f,0x1005f5f,true);
    assert(front.enabled && back.enabled && front.compare==4 && back.compare==4);
    assert(front.reference==0x5f && front.readMask==0x5f && front.writeMask==0);
    assert(!g3_gaia_stencil_face(0,0,0,false).enabled);
    assert(g3_gaia_stencil_face(0x400439,0x1005f5f,0xff,true).reference==0x5f);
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

"""Source transform: exact-loaded Gaia + actual shadow receiver/typed slot.
No GPU work occurs while importing or generating sources.
"""
from pathlib import Path
import sys


def replace_once(s, old, new):
    if s.count(old)!=1:
        raise ValueError("Unknown sealed donor source boundary")
    return s.replace(old,new,1)


def host(s):
    boundary="BOOL g3ShadowScoutRelative(void) { return shadowScoutRelative; }"
    s=replace_once(s,boundary,'''static _Atomic bool gaiaShadowObserve;
static _Atomic unsigned gaiaShadowBinding;
BOOL g3ShadowScoutRelative(void) { return shadowScoutRelative || atomic_load(&gaiaShadowObserve); }
BOOL g3GaiaShadowCanArm(unsigned frame) {
    return frame && atomic_load(&gaiaShadowObserve) && !atomic_load(&shadowScoutCenter);
}
void g3GaiaShadowArm(unsigned frame) {
    unsigned expected=0;
    if(g3GaiaShadowCanArm(frame) && atomic_compare_exchange_strong(&shadowScoutCenter,&expected,frame+24))
        fprintf(stderr,"feet-window loaded_scene=gaia receiver_order_gate=1 first=%u center=%u "
                "historical_roi=0\\n",frame,frame+24);
}
void g3GaiaShadowBound(unsigned frame) {
    unsigned expected=0;
    if(atomic_load(&gaiaShadowObserve))
        atomic_compare_exchange_strong(&gaiaShadowBinding,&expected,frame);
}''')
    before="    if (airCaptureFit43(image,rendered)) return;"
    return replace_once(s,before,'''    static bool gaiaShadowRequested;
    if(airGaiaHeadlessEnabled() && g3AirCheckpointPayloadRead()) {
        atomic_store(&shadowScoutFrame,frames);
        atomic_store(&gaiaShadowObserve,true);
        unsigned paired=atomic_load(&gaiaShadowBinding);
        if(!gaiaShadowRequested && paired && rendered && frames>=paired && frames<=paired+3) {
            FILE *proof=fopen("gaia-fit43-after-scene.request","wx");
            if(proof) {
                fclose(proof);
                gaiaShadowRequested=true;
                fprintf(stderr,"feet-pixels candidate_bound_frame=%u source_frame=%u "
                        "coverage=unknown visual_review_required=1\\n",paired,frames);
            }
        }
    }
'''+before)


def geometry(s, independent=False):
    site="""    batch.draws++;
#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutActive()) {"""
    new="""    batch.draws++;
#if G3_SHADOW_METADATA_SCOUT
#if G3_AIR_GAIA_SHADOW_AUTOSAMPLE
    extern BOOL g3GaiaShadowCanArm(unsigned);
    extern void g3GaiaShadowArm(unsigned);
    extern void g3GaiaShadowBound(unsigned);
    if(draw->vs==G3_SHADOW_RECEIVER_VS && draw->ps==G3_SHADOW_RECEIVER_PS &&
       g3GaiaShadowCanArm(g3ShadowScoutOutput())) {
        const G3ShadowReceiverMeta gaia={
            .vs=draw->vs,.ps=draw->ps,.destination=draw->address,.count=draw->index_count,
            .mask=mask,.control=control,.blend=c[0x1e0],.stencil=stencil,.secondary=second!=nil,
            .color=target.width==1280 && target.height==720 && target.sampleCount==2 &&
                   target.pixelFormat==MTLPixelFormatBGRA8Unorm,
            .depth=depth && depth.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 &&
                   depth.width==1280 && depth.height==720 && depth.sampleCount==2,
        };
        const BOOL base=!(g3_shadow_receiver_reject(gaia)&~G3ShadowWrongDestination) && batch.draws==1 &&
           g3TextureRoot(target) && g3TextureRoot(G3_SURFACE_GET(draw->address))==g3TextureRoot(target);
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
        G3TextureTargetStamp snapshot={0};
        const BOOL actualRoot=base && _textureUsageMode==G3TextureExactColor && !g3TextureContent(target) &&
                             [_replay shadowObservedStamp:&snapshot address:draw->address];
        const G3ShadowBenchArm arm={.base=base,.bench=g3GaiaBenchEnabled(),.pass=batch->scoutPass,
            .store=batch->scoutStore==MTLStoreActionStore || batch->scoutStore==MTLStoreActionStoreAndMultisampleResolve,
            .owner=actualRoot};
        if(g3_shadow_bench_receiver_arm(arm)) g3GaiaShadowArm(g3ShadowScoutOutput());
#else
        if(base) g3GaiaShadowArm(g3ShadowScoutOutput());
#endif
    }
#endif
    if(g3ScoutActive()) {"""
    s=replace_once(s,site,new)
    if independent:
        slot='                fprintf(stderr,"feet-slot-chain'
        return replace_once(s,slot,'''#if G3_AIR_GAIA_SHADOW_AUTOSAMPLE
                if(n==0 && qualified==G3SlotOrderedCandidate
#if G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
                   && (!g3GaiaBenchEnabled() || g3GaiaBenchProduced)
#endif
                   )
                    g3GaiaShadowBound(frame);
#endif
'''+slot)
    link="            g3ScoutLineage.consumer=g3ScoutStamp(stamp);"
    return replace_once(s,link,link+'''
#if G3_AIR_GAIA_SHADOW_AUTOSAMPLE
            if(known && g3ScoutLineage.sameResolve && g3ScoutLineage.typedView && g3ScoutDynamicSlot==3 &&
               g3ScoutLineage.resolveOrder>=g3ScoutLineage.producerOrder &&
               g3ScoutLineage.resolveOrder<order)
                g3GaiaShadowBound(frame);
#endif''')


if __name__=="__main__":
    method,path,out=sys.argv[1:]
    transform={"host":host,"geometry":geometry}[method]
    Path(out).write_text(transform(Path(path).read_text()))

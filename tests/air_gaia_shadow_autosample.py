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


def bench_world_host(s):
    '''Isolated bench only: scene admission needs a fresh human-reviewed runtime preview.'''
    s=replace_once(s,'static _Atomic bool gaiaShadowObserve;', '''#include "GaiaShadowSample.h"
static G3GaiaWorldPreview airGaiaActualPreview;
static _Atomic unsigned airGaiaWorldUntil;
static unsigned airGaiaPayloadFirstOutput;
static _Atomic bool gaiaShadowObserve;''')
    s=replace_once(s,'    ++frames;\n    airGaiaObserveFrame(image,rendered);',
        '''    extern void g3GaiaBenchOutputBoundary(unsigned);
    extern void g3GaiaBenchGroundOutputObserved(unsigned);
    g3GaiaBenchOutputBoundary(frames);
    ++frames;
    g3GaiaBenchGroundOutputObserved(frames);
    airGaiaObserveFrame(image,rendered);''')
    s=replace_once(s,'    return frame && atomic_load(&gaiaShadowObserve) && !atomic_load(&shadowScoutCenter);',
        '''    return frame && frame<=atomic_load(&airGaiaWorldUntil) &&
           atomic_load(&gaiaShadowObserve) && !atomic_load(&shadowScoutCenter);''')
    s=replace_once(s,'    fprintf(stderr,"AIR_GAIA_PREVIEW id=%u frame=%u diagnostic_only=1\\n",sampled,frames);',
        '''    airGaiaActualPreview=(G3GaiaWorldPreview){sampled,frames};
    fprintf(stderr,"AIR_GAIA_PREVIEW id=%u frame=%u diagnostic_only=1\\n",sampled,frames);''')
    s=replace_once(s,'        atomic_store(&gaiaShadowObserve,true);','''        if(!airGaiaPayloadFirstOutput) airGaiaPayloadFirstOutput=frames;
        FILE *world=!atomic_load(&gaiaShadowObserve) && (frames&7)==0 ? fopen("gaia-bench-world.request","r") : NULL;
        if(world) {
            char line[80],kind[16],extra;
            G3GaiaWorldPreview request={0};
            const BOOL parsed=fgets(line,sizeof line,world) && fgetc(world)==EOF &&
                sscanf(line,"%u %u %15s %c",&request.id,&request.frame,kind,&extra)==3;
            fclose(world);
            if(!unlink("gaia-bench-world.request") &&
               parsed && !atomic_load(&gaiaShadowObserve) &&
               g3_gaia_world_preview(request,airGaiaActualPreview,airGaiaPayloadFirstOutput,frames,
                    !strcmp(kind,"world-not-omega"))) {
                atomic_store(&airGaiaWorldUntil,request.frame+720);
                atomic_store(&gaiaShadowObserve,true);
                fprintf(stderr,"gaia-bench-world visual_operator=1 preview=%u preview_frame=%u "
                        "roi_verified=0\\n",request.id,request.frame);
            } else fprintf(stderr,"gaia-bench-world rejected stale-invalid-or-already-promoted\\n");
        }''')

    s=replace_once(s,'''    static unsigned sampled;
    if(!airGaiaHeadlessEnabled() || !rendered || sampled>=8 ||
       image.width!=1280 || image.height!=720 || unlink("gaia-menu-picture.request"))return;''',
        '''    static unsigned sampled;
    static bool pairedPreview;
    const unsigned bound=atomic_load(&gaiaShadowBinding);
    const BOOL paired=bound && !pairedPreview && frames>=bound && frames-bound<=3;
    if(!airGaiaHeadlessEnabled() || !rendered || image.width!=1280 || image.height!=720 ||
       (!paired && (sampled>=8 || unlink("gaia-menu-picture.request"))))return;''')
    s=replace_once(s,'    NSString *where=[NSString stringWithFormat:@"gaia-observe-%02u.png",++sampled];',
        '''    NSString *where=paired ? @"gaia-bench-paired-preview.png" :
        [NSString stringWithFormat:@"gaia-observe-%02u.png",++sampled];''')
    return replace_once(s,'    airGaiaActualPreview=(G3GaiaWorldPreview){sampled,frames};',
        '''    if(paired) {
        pairedPreview=true;
        fprintf(stderr,"gaia-bench-paired-preview receiver_frame=%u output_frame=%u roi_verified=0\\n",bound,frames);
        return;
    }
    airGaiaActualPreview=(G3GaiaWorldPreview){sampled,frames};''')


def bench_fit_screen(s, donor):
    '''Restore the isolated, previously sealed format-fit capture method.'''
    start='#if TARGET_OS_OSX && G3_AIR_CAPTURE_FIT43\n#include "AirFit43Pixels.h"'
    boundary='- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size {'
    if donor.count(start)!=1 or donor.count(boundary)!=1 or start in s:
        raise ValueError("Unknown or duplicate exact capture adapter")
    section=donor[donor.index(start):donor.index(boundary)]
    if section.count("- (NSData *)airCaptureStockFit43:")!=1 or not section.rstrip().endswith("#endif"):
        raise ValueError("Missing sealed capture method")
    blank="static BOOL encodeVideoOutBlank("
    if donor.count(blank)!=1 or blank in s:
        raise ValueError("Missing isolated blank helper")
    helper=donor[donor.index(blank):donor.index(start)]
    if not helper.rstrip().endswith("}"):
        raise ValueError("Unexpected isolated blank helper")
    return replace_once(s,boundary,"#if TARGET_OS_OSX && G3_AIR_CAPTURE_FIT43\n"+helper+"#endif\n"+section+boundary)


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
    transform={"host":host,"bench-world-host":bench_world_host,"geometry":geometry}[method]
    Path(out).write_text(transform(Path(path).read_text()))

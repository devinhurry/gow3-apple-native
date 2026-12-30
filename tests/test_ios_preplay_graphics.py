# SPDX-License-Identifier: GPL-2.0-or-later
import os
import pathlib
import platform
import sys
import re
import subprocess
import tempfile
import unittest

IOS = pathlib.Path(__file__).resolve().parents[1] / "packaging/ios"


class PrePlay(unittest.TestCase):
    def test_adaptive_scene_and_pacing(self):
        for source in ("ios_adaptive_scene.c", "ios_actual_present_intervals.c", "ios_pacing_observation.c", "ios_frame_slots.c"):
            with self.subTest(source=source), tempfile.TemporaryDirectory() as tmp:
                out = pathlib.Path(tmp) / "test"
                subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                                "-I", str(IOS), str(pathlib.Path(__file__).with_name(source)),
                                "-lm", "-o", str(out)], check=True)
                subprocess.run([out], check=True)

    def test_output_and_presentation_policy(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = pathlib.Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", str(IOS), "-x", "c", "-", "-o", str(out)], input=r'''
#include <assert.h>
#include "PrePlayGraphics.h"
#include "FrameSchedule.h"
#include "PlayAspect.h"
int main(void) {
    assert(g3PlayOutputHeight(960,16,9)==540);
    assert(g3PlayOutputHeight(1280,16,9)==720);
    assert(g3PlayOutputHeight(0,16,9)==0);
    const unsigned rates[]={24,30,40,48,60,80,120};
    const int targets[]={48,60,80,120,120};
    assert(!g3CanGenerate(0) && !g3CanGenerate(25) && !g3PrePlayCap(90));
    for (unsigned i=0;i<7;i++) {
        unsigned rate=rates[i];
        assert(g3PrePlayCap(rate)==rate && g3CanGenerate(rate)==(rate<=60));
        assert(g3SourcePeriod(rate,1,rate>60)==1000000000ull/rate);
        if (rate>60) continue;
        G3FGCadence cadence={0};
        for (int j=0;j<9;j++) fg_observe(&cadence,10.+j/(double)rate,120,rate);
        assert(cadence.mode==3 && cadence.target==targets[i]);
        fg_observe(&cadence,10.+9./rate,60,rate);
        assert(cadence.target==(rate==24 ? 48 : 60));
        assert(cadence.mode==(rate==60 ? 1 : 3));
    }
    assert(g3SourcePeriod(120,1,false)==1000000000ull/60);
    assert(g3SourcePeriod(120,2,true)==1000000000ull/30);
    assert(g3SourcePeriod(0,1,true)==0);
    const double refresh60=1./60, epoch=287213.5;
    G3FGLinkClock clock={0};
    assert(!g3FGLinkPlan(clock,refresh60,epoch,epoch-refresh60,0,1).original);
    g3FGLinkObserve(&clock,NAN,epoch,refresh60);
    g3FGLinkObserve(&clock,epoch,epoch,refresh60);
    assert(!clock.target);
    g3FGLinkObserve(&clock,epoch,epoch-2*refresh60,refresh60);
    assert(clock.target==epoch);
    double lead=clock.lead;
    g3FGLinkObserve(&clock,epoch+refresh60,epoch,refresh60);
    assert(clock.lead==lead);
    // A 60 Hz display has 20 free ticks per second for a 40 fps source,
    // and none for a locked 60 fps source. Sweep fractional phases.
    for (int rate=30;rate<=60;rate++) for (int phase=0;phase<32;phase++) {
        int count=0;
        double p=epoch+(phase+.31)*refresh60/32;
        for (int j=1;j<=rate;j++) {
            double t=p+j/(double)rate, previous=p+(j-1)/(double)rate;
            double lastTick=epoch+round((previous+lead-epoch)/refresh60)*refresh60;
            G3FGLinkClock current={lastTick,lead};
            G3FGLinkPlan plan=g3FGLinkPlan(current,refresh60,t,previous,lastTick,0);
            assert(fabs(plan.original-t-lead)<=refresh60/2+1e-8);
            if (!plan.midpoint) continue;
            ++count;
            double mid=plan.original-refresh60;
            assert(mid>lastTick);
            current.target=mid;
            assert(!g3FGLinkPlan(current,refresh60,t,previous,lastTick,0).midpoint);
            assert(g3FGLinkPlan(current,refresh60,t,previous,lastTick,1).midpoint);
            assert(!g3FGLinkPlan(current,refresh60,t,previous,mid,1).midpoint);
            assert(fg_frame_for_update(mid,refresh60,plan.original,mid,1,1)==FG_TICK_GENERATED);
            assert(fg_frame_for_update(plan.original,refresh60,plan.original,mid,1,1)==FG_TICK_ORIGINAL);
        }
        assert(count==60-rate);
    }
    const double dt=1./120, original=1+2*dt, mid=1+dt;
    assert(fg_frame_for_update(mid,dt,original,mid,1,1)==FG_TICK_GENERATED);
    assert(fg_frame_for_update(mid,dt,original,mid,1,0)==FG_TICK_EMPTY);
    assert(fg_frame_for_update(original,dt,original,mid,1,1)==FG_TICK_ORIGINAL);
    assert(fg_frame_for_update(original,dt,original,mid,0,1)==FG_TICK_EMPTY);
    assert(g3PairTime(10,48,1,dt)==10-.5/48);
    assert(g3PairTime(10,80,1,dt)==10-.5/80);
    assert(g3PairTime(10,60,1,dt)==10-dt/2);
    for (unsigned i=0;i<3;i++) {
        int target=(int[]){48,60,80}[i];
        double deadline=g3PairTime(10,target,1,dt);
        assert(!g3PairSeedExpired(10,target,1,dt,deadline-.001));
        assert(g3PairSeedExpired(10,target,1,dt,deadline));
        assert(g3PairSeedExpired(10,target,1,dt,10.42));
        assert(!g3PairSeedExpired(10.42+1./30,target,1,dt,10.42));
    }
    // Sweep every phase of common display rates, including fractional
    // periods and exact rounding boundaries at large absolute timestamps.
    const double hz[]={59.94,60,80,90,119.88,120};
    for (unsigned i=0;i<6;i++) {
        double refresh=1./hz[i];
        for (unsigned j=0;j<4;j++) {
            int target=(int[]){48,60,80,120}[j];
            double interval=1./(double[]){24,30,40,48}[j];
            for (unsigned k=0;k<=1024;k++) {
                double seed=285615.632, now=seed+refresh*(7+k/1024.);
                double restart=g3PairRestart(now,interval,target,seed,refresh);
                double at=g3PairTime(restart,target,seed,refresh);
                assert(at>now && at<=g3PairTime(now+interval,target,seed,refresh));
                assert(restart<=now+interval && restart>=now+interval/2);
                if (hz[i]>=target) {
                    double mid=g3PairTime(restart+interval/2,target,seed,refresh);
                    double next=g3PairTime(restart+interval,target,seed,refresh);
                    assert(at<mid && mid<next);
                }
            }
        }
    }
    assert(fabs(g3PairRestart(12,1./30,60,1,1./60)-(12+1./60))<1e-9);
}
''', text=True, check=True)
            subprocess.run([out], check=True)

    def test_metal_display_targets_and_retained_token(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = pathlib.Path(tmp) / "targets"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(IOS),
                            "-x", "c", "-", "-o", str(out)], input=r'''
#include <assert.h>
#include "MetalDisplayLink30.h"
int main(void) {
    G3Link30Phase primed={0};
    assert(!g3Link30Prime(&primed,false,false,1));
    assert(!g3Link30Prime(&primed,true,true,1));
    assert(g3Link30Prime(&primed,true,false,1));
    assert(!g3Link30Prime(&primed,true,false,1+1./60));
    assert(!g3Link30Due(primed,1+1./60));
    assert(g3Link30Due(primed,1+1./30));
    g3Link30Admit(&primed,1,1+1./30);
    assert(!g3Link30Prime(&primed,true,false,1+2./30));
    assert(g3Link30Due(primed,1+2./30+1e-9));
    const unsigned rates[]={30,40,48,50,60,80,90,120};
    for (unsigned r=0;r<sizeof rates/sizeof rates[0];r++) {
        const unsigned hz=rates[r];
        G3Link30Phase phase={0};
        unsigned shown=0, ticks=0, gap=hz/30;
        for (unsigned i=0;i<hz*60;i++) {
            const double t=1+(double)i/hz+(i%7)*.0001;
            assert(g3Link30Observe(&phase,t,r&1 ? 1./hz : 0));
            assert(!g3Link30Observe(&phase,t,1./hz));
            if (g3Link30Due(phase,t)) {
                assert(!shown || i-ticks>=gap);
                assert(g3Link30Pending(phase,i+1));
                g3Link30Admit(&phase,i+1,t);
                assert(!g3Link30Pending(phase,i+1));
                ticks=i; ++shown;
            }
        }
        assert(shown>=1799 && shown<=1801);
        assert(!g3Link30Due(phase,NAN));
        assert(!g3Link30Due(phase,phase.lastTarget));
        g3Link30Invalidate(&phase);
        assert(!g3Link30Pending(phase,0));
        assert(g3Link30Pending(phase,phase.picture));
        assert(g3Link30Due(phase,phase.lastTarget+9));
        g3Link30Admit(&phase,phase.picture,phase.lastTarget+9);
        assert(!g3Link30Pending(phase,phase.picture));
        assert(!g3Link30Due(phase,phase.lastTarget+0.01));
    }
    G3Link30Phase variable={0};
    unsigned admitted=0,steps=0;
    double t=42;
    for (unsigned i=0;i<6;i++) {
        const unsigned hz=rates[(i+1)%8];
        for (unsigned j=0;j<hz*4;j++) {
            t+=1./hz;
            if (j==3) continue; // lost callback, not a new refresh rate
            assert(g3Link30Observe(&variable,t,1./hz));
            if (g3Link30Due(variable,t)) {
                g3Link30Admit(&variable,++steps,t);
                assert(!g3Link30Due(variable,t));
                admitted++;
            }
        }
    }
    assert(admitted>=718 && admitted<=722);
    assert(!g3Link30Observe(&variable,NAN,0) && !g3Link30Observe(&variable,-1,0));
    assert(!g3Link30Observe(&variable,t-.01,1./30));
    // At 60 Hz preserve every 20–28 FPS source with 2 or 3 ticks per
    // picture. A steadier cadence at the same rate must not cause flapping.
    for (unsigned fps=20;fps<=28;fps++) {
        G3Link30Phase fight={0};
        G3Link30Cadence cadence={0};
        unsigned count=0,changes=0;
        for (unsigned i=0;i<600;i++) {
            if (!cadence.fine && i%2) continue;
            double tick=5+i/60.;
            uint64_t serial=1+i*fps/60;
            assert(g3Link30Observe(&fight,tick,0));
            if (!g3Link30Pending(fight,serial) || !g3Link30Due(fight,tick)) continue;
            assert(serial==count+1);
            if (count) {
                double gap=tick-fight.lastTarget;
                if (cadence.fine) assert(gap>.032 && gap<.051);
                unsigned request=g3Link30Request(&cadence,gap,serial-fight.picture);
                if (request) { assert(request==60); ++changes; }
            }
            g3Link30Admit(&fight,serial,tick);
            ++count;
        }
        assert(count==10*fps && changes==1 && cadence.fine);
        assert(!g3Link30Request(&cadence,NAN,1));
        // The phone can just reach 30 for three seconds and then miss
        // the next tick. Keep 60 Hz until there's sustained headroom.
        for (unsigned i=0;i<90;i++) assert(!g3Link30Request(&cadence,1./30,1));
        for (unsigned i=0;i<90;i++) assert(!g3Link30Request(&cadence,1./30,i%30 ? 1 : 5));
        for (unsigned i=0;i<90;i++) assert(!g3Link30Request(&cadence,1./30,i%10 ? 1 : 2));
        for (unsigned i=0;i<90;i++) assert(!g3Link30Request(&cadence,1./30,i%30<9 ? 2 : 1));
        for (unsigned i=0;i<60;i++) assert(!g3Link30Request(&cadence,2./30,1));
        for (unsigned i=0;i<89;i++) assert(!g3Link30Request(&cadence,1./30,i%3 ? 1 : 2));
        assert(g3Link30Request(&cadence,1./30,1)==30 && !cadence.fine);
    }
    G3Link30Cadence cadence={0};
    for (unsigned i=0;i<90;i++) {
        assert(!g3Link30Request(&cadence,i%30 ? 1./30 : 2./30,1));
    }
    for (unsigned i=0;i<90;i++) assert(!g3Link30Request(&cadence,2./30,1));
    assert(!cadence.fine);
    cadence.fine=true;
    for (unsigned i=0;i<89;i++) assert(!g3Link30Request(&cadence,2./30,1));
    assert(g3Link30Request(&cadence,2./30,1)==30 && !cadence.fine);
    // Model independent game publications between callbacks and immediate
    // async acquisition completion there. The old tick-only pull halves the
    // fallback cadence at 30, even though its virtual phase is correct.
    for (unsigned r=0;r<sizeof rates/sizeof rates[0];r++) {
        const unsigned hz=rates[r];
        for (unsigned fixed=0;fixed<=1;fixed++) {
            G3Link30Phase phase={0};
            bool ready=false;
            uint64_t serial=0;
            unsigned submits=0,requests=0;
            for (unsigned i=0;i<hz*12;i++) {
                const bool active=i<hz*10;
                if (active) ++serial; // guest publishes between display ticks
                if (fixed && active && !ready && g3Link30Pending(phase,serial)) {
                    ready=true; ++requests; // dispatched by publishing UI notification
                }
                double tick=5+i/(double)hz;
                assert(g3Link30Observe(&phase,tick,1./hz));
                if (!active) { ready=false; continue; }
                if (ready && g3Link30Due(phase,tick)) {
                    ready=false;
                    // Model a single rejected lifecycle submission.
                    if (i!=hz*3) { g3Link30Admit(&phase,serial,tick); ++submits; }
                    else assert(g3Link30Pending(phase,serial));
                } else if (!fixed && !ready && g3Link30Pending(phase,serial)) {
                    ready=true; ++requests; // old code only reacts at next display tick
                }
            }
            if (fixed) assert(submits>=298 && submits<=301 && requests<=submits+2);
            else if (hz==30) assert(submits<=150);
        }
    }
    G3Link30Targets w={0};
    assert(!g3Link30TargetNote(&w,NAN) && !g3Link30TargetNote(&w,0));
    for(unsigned i=0;i<120;i++) {
        double t=1+i/60.;
        assert(g3Link30TargetNote(&w,t)==(i==119));
        assert(!g3Link30TargetNote(&w,t));
    }
    assert(w.count==120 && w.maxGap<.017);
    return 0;
}
''', text=True, check=True)
            subprocess.run([out], check=True)

    @unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64" and
                         int(platform.mac_ver()[0].split(".")[0]) >= 26, "requires macOS 26 and Apple Silicon")
    def test_output_and_spatial_scaler(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = pathlib.Path(tmp) / "output"
            subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                            "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks", "-Wall", "-Wextra",
                            "-Werror", "-I", IOS, pathlib.Path(__file__).with_name("ios_play_output.m"),
                            "-framework", "Foundation", "-framework", "AppKit", "-framework", "MetalKit",
                            "-framework", "Metal", "-framework", "MetalFX", "-o", out], check=True)
            layer = os.environ.get("G3_TEST_SPATIAL_DEBUG_LAYER", "1")
            self.assertIn(layer, ("0", "1"))
            subprocess.run([out], env=dict(os.environ, MTL_DEBUG_LAYER=layer), check=True)

    @unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64" and
                         int(platform.mac_ver()[0].split(".")[0]) >= 26, "requires macOS 26 and Apple Silicon")
    def test_metal4_optical_flow(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = pathlib.Path(tmp)
            library = directory / "fgwarp.metallib"
            binary = directory / "flow"
            subprocess.run(["xcrun", "--sdk", "macosx", "metal", "-target", "air64-apple-macos26.0",
                            "-std=metal4.0", IOS / "third_party/nxnative/dm/gfx/msl/fgwarp.metal",
                            "-o", library], check=True)
            subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                            "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks", "-Wall", "-Wextra",
                            "-Werror", "-I", IOS, pathlib.Path(__file__).with_name("ios_frame_flow.m"),
                            f"-Wl,-sectcreate,__TEXT,__g3flow,{library}", "-framework", "Foundation",
                            "-framework", "Metal", "-o", binary], check=True)
            subprocess.run([binary], env=dict(os.environ, MTL_DEBUG_LAYER="1"), check=True)

    @unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64" and
                         int(platform.mac_ver()[0].split(".")[0]) >= 26, "requires macOS 26 and Apple Silicon")
    def test_temporal_and_hybrid_scalers(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = pathlib.Path(tmp)
            flow, depth = directory / "flow.metallib", directory / "depth.metallib"
            binary = directory / "temporal"
            for source, target in ((IOS / "third_party/nxnative/dm/gfx/msl/fgwarp.metal", flow),
                                   (IOS / "DepthOnly.metal", depth)):
                subprocess.run(["xcrun", "--sdk", "macosx", "metal", "-target", "air64-apple-macos26.0",
                                "-std=metal4.0", source, "-o", target], check=True)
            subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-arch", "arm64",
                            "-mmacosx-version-min=26.0", "-fobjc-arc", "-fblocks", "-Wall", "-Wextra",
                            "-Werror", "-I", IOS, pathlib.Path(__file__).with_name("ios_temporal_output.m"),
                            f"-Wl,-sectcreate,__TEXT,__g3flow,{flow}", "-framework", "Foundation",
                            "-framework", "Metal", "-framework", "MetalFX", "-o", binary], check=True)
            layer = os.environ.get("G3_TEST_TEMPORAL_DEBUG_LAYER", "1")
            self.assertIn(layer, ("0", "1"))
            subprocess.run([binary, depth], env=dict(os.environ, MTL_DEBUG_LAYER=layer), check=True)

    def test_live_rate_and_flow_switch(self):
        app=(IOS/"App.m").read_text()
        menu=(IOS/"QuickMenu.h").read_text()
        self.assertNotIn("帧率 · 下次启动生效",menu)
        self.assertIn("_quickMenu.rates=_launcher.rate.menu",app)
        self.assertIn("[weakSelf selectSourceFPS:rate frameGeneration:",app)
        self.assertIn("[owner selectSourceFPS:[owner mobileFPSCap] frameGeneration:",app)
        self.assertIn("[self selectSourceFPS:G3DefaultFPSCap frameGeneration:NO]",app)
        select=app.split("- (BOOL)selectSourceFPS:",1)[1].split("- (void)selectOutput:",1)[0]
        self.assertLess(select.index("g3CanGenerate(rate)"),select.index("[_screen applySourceFPS:"))
        self.assertLess(select.index("[_screen applySourceFPS:"),select.index("setInteger:rate"))
        self.assertIn("[self requestGamePresentation:YES]",select)
        flow=(IOS/"FrameGeneration.inc").read_text()
        apply=flow.split("- (BOOL)applySourceFPS:",1)[1].split("- (BOOL)requestFrameGeneration:",1)[0]
        self.assertLess(apply.index("g3FlowLibrary("),apply.index("gow3_ios_set_source_fps(rate)"))
        self.assertIn("[self stopMobileCappedPresentation]",apply)
        self.assertIn("g3DisplayFPSReset",apply)
        self.assertIn("self.frameGeneration=generate",apply)
        self.assertIn("self.mobilePresentationFPSCap=rate",apply)
        self.assertIn("if (_fgRetiring) return;",(IOS/"MetalDisplayLink30.inc").read_text())

    def test_actual_launcher_and_drawable_wiring(self):
        app=(IOS/"App.m").read_text()
        screen=(IOS/"Screen.m").read_text()
        self.assertIn("_playButton && !_playRequested",app)
        self.assertIn("if(![_pins[@\"preview\"] boolValue])",app)
        self.assertIn("!defined(G3_IOS_FIRST_BATTLE)",app)
        self.assertIn("_screen.mobilePresentationFPSCap=cap",app)
        self.assertIn("g3ApplyOutput(_art,_playOutputHeight)",app)
        self.assertIn("g3ApplyOutput(_art,height)",app)
        self.assertIn("[fx encodeToCommandBuffer:commands]",screen)
        self.assertIn("_host30.fallbackDrawable=nil",screen)
        self.assertIn("_screen.playViewport=[self pictureViewport]",app)
        self.assertIn("g3PictureViewport(self.view.bounds.size,[self pictureAspect])",app)
        self.assertIn("g3PictureFrame(bounds,self.view.safeAreaInsets,[self pictureAspect])",app)
        self.assertIn("[_screen requestViewport:view scene:size adaptive:adaptive]",app)
        aspect=app.split("- (void)selectAspect:",1)[1].split("- (void)selectScene:",1)[0]
        self.assertLess(aspect.index("applyViewport:"),aspect.index("setInteger:aspect"))
        self.assertIn("scene:[self sceneForAspect:aspect]",aspect)
        self.assertIn("[_launcher.aspect show:g3AspectLabel(aspect) menu:aspects]",app)
        reset=app.split("- (void)resetSettings:",1)[1].split("- (void)refreshGraphicsMenu",1)[0]
        self.assertIn("G3PictureAspectKey",reset)
        host=(IOS.parents[1]/"tests/ios_play.m").read_text()
        for viewport in ("bounds.size", "CGSizeMake(view.width,view.height)"):
            self.assertRegex(host, r"screen\.playViewport="+re.escape(viewport)+r";\s*if \(!configureScene\(screen\)\)")
        self.assertIn("_art.autoResizeDrawable = !_screen.showVideo || !_playOutputHeight",app)
        draw=screen.split("- (void)drawInMTKView:",1)[1]
        self.assertLess(draw.index("if (_host30 || g3LayerLeased"),draw.index("view.currentDrawable"))
        driver=(IOS/"MetalDisplayLink30.inc").read_text()
        self.assertIn("CAFrameRateRangeMake(30,30,30)",screen)
        self.assertIn("g3Link30Request(&cadence",driver)
        self.assertIn("driver.metal.preferredFrameRateRange",driver)
        self.assertIn("target:update.targetPresentationTimestamp",screen)
        self.assertIn("drawable:update.drawable",screen)
        self.assertLess(screen.index("- (void)startFallback {"),screen.index("displayLinkWithTarget:self selector:@selector(fallbackTick:)"))
        fallback=screen.split("- (void)startFallback {",1)[1].split("}",1)[0]
        self.assertLess(fallback.index("[self invalidate]"),fallback.index("displayLinkWithTarget"))
        self.assertIn("if (_host30InFlight>=G3Link30MaxInFlight) return",driver)
        self.assertIn("g3Link30Pending(_host30Phase,picture)",driver)
        self.assertIn("g3Link30Invalidate(&_host30Phase)",driver)
        self.assertIn("present-driver-targets",driver)
        self.assertNotIn("nextDrawable]",driver)
        acquire=screen.split("- (void)acquireFallbackDrawable {",1)[1].split("@end",1)[0]
        self.assertLess(acquire.index("g3LayerLeased(layer)"),acquire.index("objc_setAssociatedObject"))
        self.assertLess(acquire.index("dispatch_get_global_queue"),acquire.index("[layer nextDrawable]"))
        self.assertLess(acquire.index("[layer nextDrawable]"),acquire.index("dispatch_get_main_queue"))
        self.assertIn("state.generation==driver.generation",acquire)
        self.assertIn("CGSizeEqualToSize(requested,current.drawableSize)",acquire)
        self.assertIn("!_host30 && g3LayerLeased",driver)
        notifier=driver.split("- (void)requestMobilePresentation:",1)[1].split("- (void)host30Tick:",1)[0]
        self.assertIn("[self prefetchHost30:_host30]",notifier)
        self.assertIn("if (owner) [owner prefetchHost30:owner->_host30]",driver)
        self.assertIn("return source ? accepted : submitted",screen)
        self.assertIn("if (accepted) *accepted=committed",screen)
        self.assertNotIn("g3PrePlayPresentDelay",draw)
        self.assertIn("scene.generation",draw)
        self.assertIn("g3PlayExtent(720,viewport.width,viewport.height)",screen)
        self.assertIn("children:@[aspects,scene,dynamic,outputs,fx]",app)
        self.assertIn("[self applyViewport:[self pictureViewport] scene:size adaptive:[self adaptiveSceneSelected]]",app)
        self.assertIn(".width=1280,.height=720",screen)

    def test_independent_render_limit_and_dynamic_switch(self):
        app=(IOS/"App.m").read_text()
        switch=app.split("- (void)selectAdaptiveScene:",1)[1].split("- (void)selectScene:",1)[0]
        self.assertIn("scene:[self sceneChoice] adaptive:adaptive",switch)
        self.assertLess(switch.index("applyViewport:"),switch.index("setBool:adaptive"))
        self.assertNotIn("G3CustomSceneSize",switch)
        self.assertNotIn("G3ScenePreset",switch)
        select=app.split("- (void)selectScene:",1)[1].split("- (UIMenu *)sceneMenu",1)[0]
        self.assertNotIn('forKey:@"G3AdaptiveScene"',select)
        self.assertIn("adaptive:[self adaptiveSceneSelected]",select)
        self.assertIn("_launcher.adaptive.on=[self adaptiveSceneSelected]",app)
        self.assertIn("[weakSelf selectAdaptiveScene:",app)
        self.assertIn("[owner selectAdaptiveScene:",app)
        self.assertIn("scene:[self sceneChoice] adaptive:[self adaptiveSceneSelected]",app)
        self.assertIn("g3AdaptiveCeiling(limit)",(IOS/"SceneResize.inc").read_text())

    def test_render_menu_only_offers_presets(self):
        app=(IOS/"App.m").read_text()
        menu=app.split("- (UIMenu *)sceneMenu",1)[1].split("#endif",1)[0]
        self.assertIn("for (NSNumber *value in g3ScenePresets())",menu)
        self.assertNotIn("editScene",app)
        self.assertNotIn("自定义",menu)
        self.assertNotIn('objectForKey:@"G3CustomSceneSize"',app)
        host=(IOS.parents[1]/"tests/ios_play.m").read_text()
        self.assertNotIn("NSComboBox",host)
        self.assertIn(".preset=sizes.selectedItem.tag",host)

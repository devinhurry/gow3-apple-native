// SPDX-License-Identifier: GPL-2.0-or-later
// Main-thread adapter. Warm up on the native presenter, then give the
// framegen worker exclusive ownership of this layer until invalidated.
- (uint64_t)generatedPresented { return atomic_load(&_generatedPresented); }
- (void)stopFrameGeneration {
    if (_fg) {
        // Stop new VideoOut submissions before invalidating the display
        // links or releasing the worker's outstanding jobs.
        @synchronized(_displayRing) { _publicationFG=nil; }
        // A paired present may still be inside nextDrawable on the serial
        // worker. Hand the layer back asynchronously before starting a link.
        _fgRetiring=YES;
        __weak MTKView *view=_fgView;
        [_fg stopWithCompletion:^{
            self->_fgRetiring=NO;
            if (self.showVideo) requestDraw(view);
        }];
        _fg=nil;
        _fgView=nil;
    }
    _fgPicture=0;
    _fgCadence=(G3FGCadence){0};
}
- (BOOL)applySourceFPS:(unsigned)rate frameGeneration:(BOOL)generate {
    NSAssert(NSThread.isMainThread,@"Change presentation on the main thread");
    if (rate==self.mobilePresentationFPSCap && generate==self.frameGeneration) return YES;
    if (generate) {
        if (!_displayRing || !g3CanGenerate(rate)) return NO;
        // A game launched without interpolation has not loaded the embedded
        // library yet. Keep the old presenter running if loading fails.
        if (!_flowLibrary) {
            NSError *error=nil;
            _flowLibrary=g3FlowLibrary(_device,&error);
            if (!_flowLibrary) {
                g3RenderLog("framegen library unavailable: %s",error.description.UTF8String ?: "missing __g3flow");
                return NO;
            }
        }
    }
    if (!gow3_ios_set_source_fps(rate)) return NO;
#if TARGET_OS_IOS && defined(GOW3_IOS_PLAY) && !defined(G3_IOS_FIRST_BATTLE)
    [self stopMobileCappedPresentation]; // Also ends the previous flow session.
    os_unfair_lock_lock(&_hudDisplayLock);
    if (_hudDisplayFPS.enabled) g3DisplayFPSReset(&_hudDisplayFPS,true);
    [self resetHUDMetricsLocked];
    os_unfair_lock_unlock(&_hudDisplayLock);
#else
    [self stopFrameGeneration];
#endif
    self.mobilePresentationFPSCap=rate;
    self.frameGeneration=generate;
    g3RenderLog("play-rate source=%u framegen=%d",rate,generate);
    return YES;
}
- (BOOL)requestFrameGeneration:(MTKView *)view {
    if (_fgRetiring) return YES;
#if TARGET_OS_IOS && defined(GOW3_IOS_PLAY) && !defined(G3_IOS_FIRST_BATTLE)
    if (g3LayerLeased((CAMetalLayer *)view.layer)) return YES;
#endif
    uint64_t scene=0;
#if TARGET_OS_IOS
    G3MobileState state=g3_mobile_state();
    scene=state.generation;
    int hz=(int)view.window.windowScene.screen.maximumFramesPerSecond;
    BOOL active=state.active;
#else
    int hz=(int)view.window.screen.maximumFramesPerSecond;
    BOOL active=(view.window.occlusionState&NSWindowOcclusionStateVisible)!=0;
#endif
    CAMetalLayer *layer=(CAMetalLayer *)view.layer;
    int screenRate=fg_screen_rate(hz);
    if (!self.frameGeneration || !_displayRing || !active || !self.showVideo || !view.window || !screenRate ||
        view.drawableSize.width<1 || view.drawableSize.height<1) {
        [self stopFrameGeneration];
        return NO;
    }
    uint64_t picture;
    id<MTLTexture> source;
    double time;
    BOOL enhanced,spatial;
    @synchronized(_displayRing) {
        source=_displayRing.current;
        G3RingRead selection=[_displayRing readForSource:source];
        picture=selection.ticket;
        time=_displayRing->publishedAt;
        enhanced=selection.enhanced;
        spatial=enhanced ? selection.spatialAfterTemporal : self.upscaleMode==G3UpscaleSpatial;
    }
    if (!source || !picture) return NO;
    NSUInteger width,height;
    // Temporal history only sees real frames. Preserve the reconstructed
    // image through interpolation, then spatially scale both outputs alike.
    if (enhanced) { width=source.width; height=source.height; }
    else fg_extent(source.width,source.height,&width,&height);
    // Like nxnative's applied cap, follow explicit guest holds (e.g. a
    // 30 Hz movie) without switching modes on brief GPU slowdowns.
    unsigned cap=MIN(self.mobilePresentationFPSCap,gow3_ios_video_rate());
    if (_fg && (_fg->layer!=layer || _fg->generation!=scene || _fg->screenRate!=screenRate ||
                _fg->temporal!=enhanced || _fg->spatial!=spatial || _fg->width!=width || _fg->height!=height || _fg->sourceRate!=cap)) {
        [self stopFrameGeneration];
        return YES;
    }
    // Keep the lifecycle and configuration checks above on main, but never
    // capture a second time or update cadence from a delayed notification.
    if (_publicationFG) return YES;
    if (_fgPicture==picture) return _fg!=nil;
    uint64_t last=_fg ? _fgPicture : 0;
    _fgPicture=picture;
    fg_observe(&_fgCadence,time,screenRate,cap);
    if (!_fg) {
        if (_fgCadence.mode!=3) { _fgCadence.stable=0; return NO; }
        if (!_fgCadence.stable++) { _fgCadence.stable_since=time; return NO; }
        if (_fgCadence.stable<8 || time-_fgCadence.stable_since<.5) return NO;
        G3FrameGeneration *session=[G3FrameGeneration new];
        session->graphMode=_graph.mode;
        session->layer=layer; session->generation=scene; session->screenRate=screenRate;
        session->width=width; session->height=height; session->spatial=spatial; session->temporal=enhanced;
#if TARGET_OS_OSX
        session->screen=view.window.screen;
        session->traceFlow=g3RenderFlag("G3_GRAPH_DISPLAY");
#endif
        session->failure=^(NSString *message) {
            g3RenderLog("framegen failed: %s",message.UTF8String);
            g3_submit_failed();
            gow3_ios_post_stop("Metal 4 frame generation failed");
        };
        __weak G3Screen *weak=self;
#if TARGET_OS_IOS && defined(GOW3_IOS_PLAY)
        session->flowCompleted=^(id<MTL4CommitFeedback> feedback) {
            [weak recordHUDFlow:feedback];
        };
#endif
        session->resumeInputs=^(G3FrameGeneration *owner) {
            [weak capturePublishedFrame:owner];
        };
        session->submit=^BOOL(id<MTLTexture> image,id<MTLTexture> output,id<CAMetalDrawable> drawable,G3FGPresent *plan) {
            NSError *error=nil;
            BOOL accepted=NO;
            if (![weak renderSource:image target:output drawable:drawable completion:plan.completed
                            retire:nil accepted:&accepted plan:plan error:&error]) {
                if (error) g3RenderLog("framegen encoding error: %s",error.description.UTF8String);
                if (drawable && !plan.owner.stopped) [plan.owner fail:@"present encoding failed"];
            }
            return accepted;
        };
        NSError *error=nil;
        if (![session start:_compiler library:_flowLibrary source:cap target:_fgCadence.target error:&error]) {
            session->failure(error.description ?: @"session initialization");
            [session stop];
            return YES;
        }
        _fg=session;
        _fgView=view;
    }
    @synchronized(_displayRing) {
        // Creation can overlap new VideoOut copies. A later notification
        // will capture the new ticket, never label it with an earlier time.
        if (picture!=_displayRing->picture) {
            _fgPicture=last;
            return YES;
        }
        if (![_fg capture:_displayRing after:last interpolate:_fgCadence.mode==3]) {
            [_fg fail:@"capture"];
        } else if ([_fg usesPublicationClock] && _displayRing->admitted==picture) {
            _publicationLimit=self.mobilePresentationFPSCap;
            _publicationFG=_fg;
        }
    }
    return YES;
}

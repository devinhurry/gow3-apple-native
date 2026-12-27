// SPDX-License-Identifier: GPL-2.0-or-later
// Main-thread adapter. Warm up on the native presenter, then give the
// framegen worker exclusive ownership of this layer until invalidated.
- (uint64_t)generatedPresented { return atomic_load(&_generatedPresented); }
- (void)stopFrameGeneration {
    [_fg stop]; _fg=nil;
    _fgPicture=0;
    _fgCadence=(G3FGCadence){0};
}
- (BOOL)requestFrameGeneration:(MTKView *)view {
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
    @synchronized(_displayRing) {
        source=_displayRing.current;
        picture=_displayRing->picture;
        time=_displayRing->publishedAt;
    }
    if (!source) return NO;
    NSUInteger width,height;
    fg_extent(source.width,source.height,&width,&height);
    // Like nxnative's applied cap, follow explicit guest holds (e.g. a
    // 30 Hz movie) without switching modes on brief GPU slowdowns.
    unsigned cap=MIN(self.mobilePresentationFPSCap,gow3_ios_video_rate());
    if (_fg && (_fg->layer!=layer || _fg->generation!=scene || _fg->screenRate!=screenRate ||
                _fg->width!=width || _fg->height!=height || _fg->sourceRate!=cap)) [self stopFrameGeneration];
    if (_fgPicture==picture) return _fg!=nil;
    _fgPicture=picture;
    fg_observe(&_fgCadence,time,screenRate,cap);
    if (!_fg) {
        if (_fgCadence.mode!=3) { _fgCadence.stable=0; return NO; }
        if (!_fgCadence.stable++) { _fgCadence.stable_since=time; return NO; }
        if (_fgCadence.stable<8 || time-_fgCadence.stable_since<.5) return NO;
        G3FrameGeneration *session=[G3FrameGeneration new];
        session->layer=layer; session->generation=scene; session->screenRate=screenRate;
        session->width=width; session->height=height;
#if TARGET_OS_OSX
        session->screen=view.window.screen;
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
    }
    @synchronized(_displayRing) {
        // Creation can overlap new VideoOut copies. A later notification
        // will capture the new ticket, never label it with an earlier time.
        if (picture==_displayRing->picture &&
            ![_fg capture:_displayRing picture:picture time:time interpolate:_fgCadence.mode==3]) {
#if TARGET_OS_IOS
            if (g3_mobile_state().generation!=scene) return YES;
#endif
            _fg->failure(@"capture");
        }
    }
    return YES;
}

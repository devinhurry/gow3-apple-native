// SPDX-License-Identifier: GPL-2.0-or-later
// MetalFX creates ANE compiler workers synchronously. Do this on the boot
// thread before the guest starts, even when the initial mode is spatial.
- (BOOL)prepareTemporalForOutput:(CGSize)pixels error:(NSError **)error {
    if (!_displayRing || !g3SupportsUpscale(_device,G3UpscaleTemporal)) return YES;
    G3PlayExtent input=initialScene(atomic_load(&_requestedScene));
    G3UpscaleMode mode=self.upscaleMode==G3UpscaleHybrid ? G3UpscaleHybrid : G3UpscaleTemporal;
    G3PlayExtent size=g3UpscalePlan(mode,input.width,input.height,pixels.width,pixels.height).temporal;
    if (!size.width) return YES;
    g3RenderLog("metalfx-temporal prepare %ux%u -> %ux%u",input.width,input.height,size.width,size.height);
    _temporalScaler=g3TemporalScaler(_device,_compiler,input,size,error);
    g3RenderLog("metalfx-temporal prepared=%d",_temporalScaler!=nil);
    return _temporalScaler!=nil;
}

// The PM4 producer owns the scene, including the full-resolution depth
// buffer. Capture Z here before any following frame can clear or alias it.
- (void)beginTemporalScene {
    G3PlayExtent target=g3UnpackScene(atomic_load(&_outputPixels));
    _temporalActive=_displayRing && g3UpscalePlan(self.upscaleMode,_scene.width,_scene.height,
                                                 target.width,target.height).temporal.width;
    _temporalZ=nil;
    _temporalReversed=NO;
    unsigned sample=(++_sceneFrame-1)%16+1;
    _jitterX=g3Halton(sample,2);
    _jitterY=g3Halton(sample,3);
}

- (BOOL)recordTemporalSource:(id<MTLTexture>)color logical:(id<MTLTexture>)logical
                      writes:(G3ScanoutWrites *)writes error:(NSError **)error {
    G3TemporalSource *old=writes.temporal;
    if (!_temporalActive) {
        if (old) writes.temporal=nil;
        return YES;
    }
    if (old && old->frame==_sceneFrame && (old->depth || !_temporalZ)) return YES;
    G3TemporalSource *scene=[G3TemporalSource new];
    scene->color=color!=logical ? color : nil;
    scene->frame=_sceneFrame;
    scene->prepared=_sceneScaler;
    scene->projection=g3PackScene(_picture);
    if (_temporalZ) {
        id<MTLTexture> z=_temporalZ;
        if (z.width!=color.width || z.height!=color.height) return NO;
        id<MTLTexture> plane=old ? old->depth : nil;
        if (!plane || plane.width!=z.width || plane.height!=z.height)
            plane=g3FXTexture(_device,MTLPixelFormatR32Float,_scene,0);
        if (!plane || ![_replay begin:error]) return NO;
        G3RGTextureWork work={0};
        if (!g3RGPlanTexture(&_graph,G3RGTemporalDepth,&work,z,plane,nil) ||
            (work.plan.native && z.sampleCount!=(_singleSample ? 1u : 2u))) return NO;
        id<MTL4ArgumentTable> args=work.plan.native && old && old->depth==plane && old->depthSource==z
            ? old->depthArgs : nil;
        BOOL hit=args!=nil;
        if (!args) {
            MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
            layout.maxTextureBindCount=2;
            args=[_device newArgumentTableWithDescriptor:layout error:error];
            if (!args) return NO;
            [args setTexture:z.gpuResourceID atIndex:0];
            [args setTexture:plane.gpuResourceID atIndex:1];
        }
        if (work.plan.native) {
            scene->depthSource=z;
            scene->depthArgs=args;
        }
        [_replay.residency addAllocation:z];
        [_replay.residency addAllocation:plane];
        id<MTL4ComputeCommandEncoder> enc=[_replay.commands computeCommandEncoder];
        if (!enc) return NO;
        orderedCompute(enc);
        g3ProfileStart(enc,'C',nil);
        G3_GRAPH(g3GraphImage("sample",0,z); g3GraphImage("write",1,plane));
        g3ProfileProgram(enc,"temporal-depth",0,z.width,z.height,z.sampleCount);
        [enc setComputePipelineState:_resolveDepthOnly];
        [enc setArgumentTable:args];
        MTLSize grid=work.plan.native ? work.size : MTLSizeMake(z.width,z.height,1);
        [enc dispatchThreads:grid threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        g3ProfileEnd(enc,0,'C');
        [enc endEncoding];
        [_replay encoded:@[z,plane,args,_resolveDepthOnly]];
        if (!g3RGFinishTexture(&_graph,&work)) return NO;
        if (hit) ++_graph.stats.temporalDepthHits;
        scene->depth=plane;
        scene->reversed=_temporalReversed;
        scene->jitterX=_jitterX;
        scene->jitterY=_jitterY;
    }
    writes.temporal=scene;
    return YES;
}

// Advance history on the original VideoOut copy only. Display callbacks,
// framegen captures and repeated presentation of a drawable never advance it.
- (BOOL)encodeTemporal:(G3TemporalSource *)scene logical:(id<MTLTexture>)logical picture:(G3Picture *)picture
              commands:(id<MTL4CommandBuffer>)cb gamma:(float)gamma view:(id<MTLTexture> *)view error:(NSError **)error {
    id<MTLTexture> color=scene ? (scene->color ?: logical) : nil;
    G3PlayExtent output=g3UnpackScene(atomic_load(&_outputPixels));
    G3UpscalePlan plan=g3UpscalePlan(self.upscaleMode,color.width,color.height,output.width,output.height);
    G3PlayExtent size=plan.temporal;
    if (!size.width) {
        [_temporal detachTextures];
        _temporal=nil;
        g3PictureSetEnhanced(picture,nil,NO);
        return YES;
    }
    G3PlayExtent input={(unsigned)color.width,(unsigned)color.height};
    const BOOL resize=!g3TemporalMatches(_temporalScaler,input,size);
    const double start=(resize || !_temporal) && g3RenderFlag("G3_GRAPH_DISPLAY") ? CACurrentMediaTime() : 0;
    double detached=start, scaled=start;
    BOOL prebuilt=NO;
    if (resize) {
        g3RenderLog("metalfx-temporal resize %ux%u -> %ux%u",input.width,input.height,size.width,size.height);
        [_temporal detachTextures];
        _temporal=nil;
        if (start) detached=CACurrentMediaTime();
        // A drawable or mode change after scene publication can change the
        // output extent. Never bind an incompatible prebuilt scaler.
        prebuilt=g3TemporalMatches(scene->prepared,input,size);
        _temporalScaler=prebuilt ? scene->prepared : g3TemporalScaler(_device,_compiler,input,size,error);
        if (!_temporalScaler) return NO;
        if (start) scaled=CACurrentMediaTime();
    }
    if (!_temporal) {
        _temporal=g3NewTemporal(_device,_compiler,_temporalLibrary,_temporalScaler,_graph.mode,error);
        if (!_temporal) return NO;
        if (start) g3RenderLog("[graph-scaler] %llu %u %u %u %u %u %.9f %.9f %.9f %.9f",
            scene->frame,input.width,input.height,size.width,size.height,prebuilt,start,detached,scaled,CACurrentMediaTime());
        g3RenderLog("Metal 4 MetalFX temporal %ux%u -> %ux%u spatial=%d target=%ux%u depth=%d",
            input.width,input.height,size.width,size.height,plan.spatial,output.width,output.height,scene->depth!=nil);
    }
    id<MTLTexture> enhanced=picture->enhanced;
    if (!enhanced || enhanced.width!=size.width || enhanced.height!=size.height) {
        enhanced=g3FXTexture(_device,_temporalScaler.outputTextureFormat,size,_temporalScaler.outputTextureUsage);
        if (!enhanced) return NO;
    }
    g3PictureSetEnhanced(picture,enhanced,plan.spatial);
    *view=g3BGR(color,MTLPixelFormatBGRA8Unorm);
    return g3TemporalEncode(_temporal,cb,scene,*view,picture->enhanced,gamma,CACurrentMediaTime(),error);
}

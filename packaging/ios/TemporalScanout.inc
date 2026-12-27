// SPDX-License-Identifier: GPL-2.0-or-later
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
    scene->projection=g3PackScene(_picture);
    if (_temporalZ) {
        id<MTLTexture> z=_temporalZ;
        if (z.width!=color.width || z.height!=color.height) return NO;
        id<MTLTexture> plane=old ? old->depth : nil;
        if (!plane || plane.width!=z.width || plane.height!=z.height)
            plane=g3FXTexture(_device,MTLPixelFormatR32Float,_scene,0);
        if (!plane || ![_replay begin:error]) return NO;
        MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
        layout.maxTextureBindCount=2;
        id<MTL4ArgumentTable> args=[_device newArgumentTableWithDescriptor:layout error:error];
        if (!args) return NO;
        [args setTexture:z.gpuResourceID atIndex:0];
        [args setTexture:plane.gpuResourceID atIndex:1];
        [_replay.residency addAllocation:z];
        [_replay.residency addAllocation:plane];
        id<MTL4ComputeCommandEncoder> enc=[_replay.commands computeCommandEncoder];
        if (!enc) return NO;
        orderedCompute(enc);
        [enc setComputePipelineState:_resolveDepthOnly];
        [enc setArgumentTable:args];
        [enc dispatchThreads:MTLSizeMake(z.width,z.height,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
        [enc endEncoding];
        [_replay encoded:@[z,plane,args,_resolveDepthOnly]];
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
        _temporal=nil;
        picture->enhanced=nil;
        picture->spatialAfterTemporal=NO;
        return YES;
    }
    id<MTL4FXTemporalScaler> s=_temporal ? _temporal->scaler : nil;
    if (!s || s.inputWidth!=color.width || s.inputHeight!=color.height ||
        s.outputWidth!=size.width || s.outputHeight!=size.height) {
        G3PlayExtent input={(unsigned)color.width,(unsigned)color.height};
        _temporal=g3NewTemporal(_device,_compiler,_temporalLibrary,input,size,error);
        if (!_temporal) return NO;
        s=_temporal->scaler;
        g3RenderLog("Metal 4 MetalFX temporal %ux%u -> %ux%u spatial=%d target=%ux%u depth=%d",
            input.width,input.height,size.width,size.height,plan.spatial,output.width,output.height,scene->depth!=nil);
    }
    if (!picture->enhanced || picture->enhanced.width!=size.width || picture->enhanced.height!=size.height)
        picture->enhanced=g3FXTexture(_device,s.outputTextureFormat,size,s.outputTextureUsage);
    picture->spatialAfterTemporal=plan.spatial;
    *view=g3BGR(color,MTLPixelFormatBGRA8Unorm);
    return g3TemporalEncode(_temporal,cb,scene,*view,picture->enhanced,gamma,CACurrentMediaTime(),error);
}

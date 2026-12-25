// SPDX-License-Identifier: GPL-2.0-or-later
// GCN T# and sampler descriptors. Index cached texture data by the complete
// descriptor. Framebuffer views stay live in the surface table instead.
#include "MaterialCache.h"
#include "MaterialGpuDetile.inc"
- (id<MTLTexture>)resolveColor:(id<MTLTexture>)source address:(uintptr_t)address format:(MTLPixelFormat)format {
    if (source.sampleCount<=1) return nil;
    NSNumber *key=@(address);
    id<MTLTexture> resolved=_resolved[key];
    if (![self validColorSource:source address:address]) return nil;
    if (resolved && ![self validColorResolve:key source:source]) resolved=nil;
    if (resolved && resolved.pixelFormat==format) return resolved;
    id<MTLTexture> view=[self colorView:source address:address format:format swizzle:NO];
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                            width:source.width height:source.height mipmapped:NO];
    desc.storageMode=MTLStorageModePrivate;
    desc.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
    resolved=[_device newTextureWithDescriptor:desc];
    NSError *error=nil;
    id<MTLResidencySet> set=_replay.residency;
    id<MTL4CommandBuffer> commands=_replay.commands;
    if (!set || !commands || !resolved || !view) return nil;
    [set addAllocation:source];
    [set addAllocation:resolved];
    MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
    pass.colorAttachments[0].texture=view;
    pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
    pass.colorAttachments[0].storeAction=MTLStoreActionStoreAndMultisampleResolve;
    pass.colorAttachments[0].resolveTexture=resolved;
    id<MTL4RenderCommandEncoder> encoder=[commands renderCommandEncoderWithDescriptor:pass];
    if (!encoder) return nil;
    orderedRender(encoder);
    g3ProfileStart(encoder,'R',pass);
    g3ProfileEnd(encoder,0,'R');
    [encoder endEncoding];
    [_replay encoded:@[commands,set,source,view,resolved]];
    _resolved[key]=resolved;
#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutActive() && g3ScoutNomination==address && g3ScoutNominationFrame==g3ShadowScoutOutput() &&
       g3ScoutRoot && g3TextureRoot(source)==g3ScoutRoot) {
        G3TextureTargetStamp stamp={0};
        if([_replay shadowObservedStamp:&stamp address:address]) {
            g3ScoutResolved=resolved;
            g3ScoutLineage.resolve=g3ScoutStamp(stamp);
            g3ScoutLineage.resolveOrder=g3ScoutOrder;
            g3ScoutLineage.resolved=true;
            g3ScoutResolveFromEffect=g3ScoutProducerEffect;
            g3ScoutResolveFromStamp=g3ScoutProducerStamp;
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
            if(g3GaiaBenchEnabled()) {
                g3GaiaBenchResolveIn=g3GaiaBenchTransfer(view.pixelFormat);
                g3GaiaBenchResolveOut=g3GaiaBenchTransfer(resolved.pixelFormat);
                g3GaiaBenchResolveIdentity=view.swizzle.red==MTLTextureSwizzleRed && view.swizzle.blue==MTLTextureSwizzleBlue &&
                    resolved.swizzle.red==MTLTextureSwizzleRed && resolved.swizzle.blue==MTLTextureSwizzleBlue;
                const BOOL sameRoot=g3TextureRoot(view)==g3ScoutRoot;
                const BOOL sameStamp=g3ScoutResolveFromEffect && g3_shadow_stamp_equal(g3ScoutResolveFromStamp,g3ScoutStamp(stamp));
                fprintf(stderr,"gaia-bench-resolve producer=%u frame=%u order=%u input_pf=%lu output_pf=%lu same_source_root=%u same_range_generation_submit=%u identity_channels=%u\n",
                        g3ScoutResolveFromEffect,g3ShadowScoutOutput(),g3ScoutOrder,
                        (unsigned long)view.pixelFormat,(unsigned long)resolved.pixelFormat,sameRoot,sameStamp,
                        g3GaiaBenchResolveIdentity);
                if(!sameRoot || !sameStamp) g3ScoutResolveFromEffect=0;
            }
#endif
            g3ScoutResolveEffect=g3ScoutEffectNext();
            if(g3ScoutResolveEffect)
                fprintf(stderr,"feet-effect id=%u kind=resolve frame=%u order=%u load=%lu store=%lu "
                        "generation=%llu last_submit=%llu producer_event=%u completeness=unknown\n",
                        g3ScoutResolveEffect,g3ShadowScoutOutput(),g3ScoutOrder,(unsigned long)pass.colorAttachments[0].loadAction,
                        (unsigned long)pass.colorAttachments[0].storeAction,
                        (unsigned long long)stamp.map,(unsigned long long)stamp.lastWrite,g3ScoutResolveFromEffect);
            if(g3ScoutRosterNext()) fprintf(stderr,
                "feet-roster kind=resolve frame=%u order=%u load=%lu store=%lu roster_complete=0\n",
                g3ShadowScoutOutput(),g3ScoutOrder,(unsigned long)pass.colorAttachments[0].loadAction,
                (unsigned long)pass.colorAttachments[0].storeAction);
        }
    }
#endif

    if (_textureUsageMode==G3TextureAdaptive) {
        G3TextureContent *content=g3TextureContent(source);
        if (content) {
            [_resolvedSources setObject:source forKey:key];
            _resolvedEpochs[key]=@(content->epoch);
        }
    }
    return resolved;
}

- (id<MTLTexture>)readableCopy:(id<MTLTexture>)source {
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:source.pixelFormat
                                                          width:source.width height:source.height mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead;
    d.storageMode=MTLStorageModePrivate;
    id<MTLTexture> copy=[_device newTextureWithDescriptor:d];
    id<MTL4CommandBuffer> commands=_replay.commands;
    NSError *err=nil;
    id<MTLResidencySet> set=_replay.residency;
    if (!copy || !commands || !set || source.sampleCount!=1) return nil;
    [set addAllocation:source.parentTexture ?: source];
    [set addAllocation:copy];
    id<MTL4ComputeCommandEncoder> encoder=[commands computeCommandEncoder];
    if (!encoder) return nil;
    orderedCompute(encoder);
    g3ProfileStart(encoder,'B',nil);
    [encoder copyFromTexture:source toTexture:copy];
    g3ProfileEnd(encoder,0,'B');
    [encoder endEncoding];
    [_replay encoded:@[source,copy,commands,set]];
    return copy;
}

- (id<MTLTexture>)material:(const uint32_t *)t {
    return [self material:t multisample:NO];
}

- (id<MTLTexture>)material:(const uint32_t *)t multisample:(BOOL)multisample {
    uintptr_t address=((uintptr_t)t[0] | ((uintptr_t)(t[1]&63)<<32))<<8;
    unsigned w=(t[2]&16383)+1,h=((t[2]>>14)&16383)+1,pitch=((t[4]>>13)&16383)+1;
    unsigned fmt=(t[1]>>20)&63,num=(t[1]>>26)&15,tile=(t[3]>>20)&31;
    if ((t[3]>>28)==10 && tile==8 && fmt==10 && num==0 && (t[3]&0xfffff)==0xfac) {
        // Linear volume texture used by the scene color grading pass.
        unsigned depth=(t[4]&8191)+1;
        if (pitch<w || pitch>512 || h>512 || depth>512) return nil;
        size_t size=(size_t)pitch*h*depth*4;
        if (size>64u*1024*1024) return nil;
        NSMutableData *lut=[NSMutableData dataWithLength:size];
        if (!g3Read(address,lut.mutableBytes,size)) return nil;
        MTLTextureDescriptor *d=[MTLTextureDescriptor new];
        d.textureType=MTLTextureType3D;
        d.pixelFormat=MTLPixelFormatRGBA8Unorm;
        d.width=w; d.height=h; d.depth=depth;
        d.storageMode=MTLStorageModeShared;
        d.usage=MTLTextureUsageShaderRead;
        id<MTLTexture> volume=[_device newTextureWithDescriptor:d];
        [volume replaceRegion:MTLRegionMake3D(0,0,0,w,h,depth) mipmapLevel:0 slice:0
                    withBytes:lut.bytes bytesPerRow:pitch*4 bytesPerImage:pitch*h*4];
        return volume;
    }
    if ((t[3]>>28)==10 && fmt==12 && num==7 && (t[3]&4095)==0x977) {
        id<MTLTexture> volume=G3_SURFACE_GET(address);
        if (volume.textureType!=MTLTextureType3D || volume.width!=w || volume.height!=h ||
            volume.depth!=(t[4]&8191)+1) return nil;
        return [volume newTextureViewWithPixelFormat:volume.pixelFormat textureType:MTLTextureType3D
                   levels:NSMakeRange(0,1) slices:NSMakeRange(0,1)
                   swizzle:MTLTextureSwizzleChannelsMake(MTLTextureSwizzleAlpha,MTLTextureSwizzleBlue,
                                                         MTLTextureSwizzleGreen,MTLTextureSwizzleRed)];
    }
    if (!address || pitch<w || pitch>8192 || h>8192 || (t[3]>>28!=9 && t[3]>>28!=11 && t[3]>>28!=13 && t[3]>>28!=14) || ((t[3]>>12)&15)) return nil;
    unsigned slot=gow3_ios_slot(address);
    id<MTLTexture> surface=slot<16 ? _targets[slot] : G3_SURFACE_GET(address);
    // Same exact layout and G/R/0/1 mapping as the specialized exposure
    // pass. This is a view of the live producer, not a CPU texture upload.
    if (t[1]>>20==0x1c5 && t[3]==0x94e00225) {
        return multisample || slot!=16 ? nil : [self exposureView:surface address:address width:w height:h];
    }
    if (surface && surface.width==w && surface.height==h && surface.sampleCount==2 && fmt==4 && num==7) {
        if (multisample && t[3]>>28==14 && ((t[3]>>16)&15)==1 &&
            surface.textureType==MTLTextureType2DMultisample &&
            surface.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 && [_replay valid:@(address)])
            return surface;
        G3Draw depth={.input_z=address,.tex_width=w,.tex_height=h};
        NSError *error=nil;
        if (![self resolveDepth:&depth error:&error]) return nil;
        return _depthPlane;
    }
    if (surface && surface.width==w && surface.height==h && surface.sampleCount>1 && fmt==10) {
        // resolveColor has checked the original owner. Its single-sample
        // derivative is not itself the owner at this guest address.
        MTLPixelFormat view=num==9 ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
        // A texture2d_ms input addresses individual samples. Retain the
        // original multisample owner and its component mapping in this case.
        if (multisample && surface.textureType==MTLTextureType2DMultisample &&
            t[3]>>28==14 && surface.sampleCount==(1u<<((t[3]>>16)&15)))
            return [self colorView:surface address:address format:view swizzle:(t[3]&4095)==0xf2e];
        id<MTLTexture> resolved=[self resolveColor:surface address:address format:view];
        return (t[3]&4095)==0xf2e ? g3BGR(resolved,view) : resolved;
    }
    if (surface && surface.width==w && surface.height==h && surface.sampleCount==1) {
        if (fmt==4 && num==7 && (surface.pixelFormat==MTLPixelFormatR32Float ||
                                  surface.pixelFormat==MTLPixelFormatDepth32Float_Stencil8))
            return slot<16 || [_replay valid:@(address)] ? surface : nil;
        if (surface.textureType==MTLTextureTypeCube && fmt==10)
            return [surface newTextureViewWithPixelFormat:surface.pixelFormat textureType:MTLTextureType2DArray
                                                  levels:NSMakeRange(0,1) slices:NSMakeRange(0,6)];
    }
    if (surface && surface.width==w && surface.height==h && surface.sampleCount==1 && fmt==10) {
        MTLPixelFormat view=num==9 ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
        if (surface.pixelFormat!=MTLPixelFormatBGRA8Unorm && surface.pixelFormat!=MTLPixelFormatBGRA8Unorm_sRGB) return nil;
        return [self colorView:surface address:address format:view swizzle:(t[3]&4095)==0xf2e];
    }
    if (tile==8 && (fmt==1 || fmt==3) && num==0 && (t[3]>>28)==9) {
        // The decoder reuses linear luma and interleaved chroma planes.
        // Always take a fresh snapshot before the guest signals them free.
        unsigned channels=fmt==3 ? 2 : 1;
        NSUInteger length=(NSUInteger)pitch*channels*h;
        if (length>32u*1024*1024) return nil;
        NSMutableData *bytes=[NSMutableData dataWithLength:length];
        if (!g3Read(address,bytes.mutableBytes,length)) return nil;
        MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
            channels==2 ? MTLPixelFormatRG8Unorm : MTLPixelFormatR8Unorm width:w height:h mipmapped:NO];
        d.storageMode=MTLStorageModeShared;
        d.usage=MTLTextureUsageShaderRead;
        if (channels==1) d.swizzle=MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed, MTLTextureSwizzleRed,
                                                                 MTLTextureSwizzleRed, MTLTextureSwizzleRed);
        id<MTLTexture> plane=[_device newTextureWithDescriptor:d];
        [plane replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:bytes.bytes bytesPerRow:pitch*channels];
        return plane;
    }
    BOOL tiled2D=(tile==10 || tile==14) && (t[3]>>28)==9 && fmt==10 && !(t[3]&0xff000);
    if ((!tiled2D && tile!=13) || (num!=0 && num!=9)) return nil;
    // Intern only descriptors. The renderer's physical cache owns the
    // actual image, its current mapping generation and the write aliases.
    NSData *key=g3MaterialKey(&_materialKeys,t);
    if (!key) return nil;
    BOOL hadObject=NO;
    id<MTLTexture> image=[_replay sampled:key wasTracked:&hadObject];
#if TARGET_OS_IOS && defined(G3_IOS_FIRST_BATTLE)
    BOOL phaseMeasure=g3PhaseActive();
    if (phaseMeasure) g3PhaseMaterialMiss(t,runtime_memory_metal_generation(),hadObject,image!=nil);
    uint64_t phasePayload=0;
#endif
    static _Thread_local uint64_t hits,misses,eligible,reasons[7],cpuNS,cpuBytes,gpuBytes,repeatBytes;
    if (_ps4DetileStats) {
        hits+=image!=nil; misses+=image==nil;
        if (hits+misses==4096) {
            fprintf(stderr,"g3-detile binds=4096 hits=%llu misses=%llu eligible=%llu gpu=%llu pass=%llu no_command=%llu pso=%llu staging=%llu encoder=%llu off=%llu cpu_ns=%llu cpu_bytes=%llu gpu_bytes=%llu stale_reupload_bytes=%llu\n",
            (unsigned long long)hits,(unsigned long long)misses,(unsigned long long)eligible,
            (unsigned long long)reasons[0],(unsigned long long)reasons[1],(unsigned long long)reasons[2],
            (unsigned long long)reasons[3],(unsigned long long)reasons[4],(unsigned long long)reasons[5],
            (unsigned long long)reasons[6],(unsigned long long)cpuNS,(unsigned long long)cpuBytes,
            (unsigned long long)gpuBytes,(unsigned long long)repeatBytes);
            hits=misses=eligible=cpuNS=cpuBytes=gpuBytes=repeatBytes=0; memset(reasons,0,sizeof reasons);
        }
    }
    if (image) return image;
    const uint64_t readEpoch=runtime_memory_metal_generation();
    uintptr_t begin=address;
    BOOL srgb=num==9;
    unsigned bytes,block=1;
    MTLPixelFormat format;
    switch (fmt) {
        case 1: bytes=1; format=MTLPixelFormatR8Unorm; break;
        case 3: bytes=2; format=MTLPixelFormatRG8Unorm; break;
        case 10: bytes=4; format=srgb ? MTLPixelFormatRGBA8Unorm_sRGB : MTLPixelFormatRGBA8Unorm; break;
        case 35: bytes=8; block=4; format=srgb ? MTLPixelFormatBC1_RGBA_sRGB : MTLPixelFormatBC1_RGBA; break;
        case 36: bytes=16; block=4; format=srgb ? MTLPixelFormatBC2_RGBA_sRGB : MTLPixelFormatBC2_RGBA; break;
        case 37: bytes=16; block=4; format=srgb ? MTLPixelFormatBC3_RGBA_sRGB : MTLPixelFormatBC3_RGBA; break;
        case 38: bytes=8; block=4; format=MTLPixelFormatBC4_RUnorm; break;
        case 39: bytes=16; block=4; format=MTLPixelFormatBC5_RGUnorm; break;
        case 41: bytes=16; block=4; format=srgb ? MTLPixelFormatBC7_RGBAUnorm_sRGB : MTLPixelFormatBC7_RGBAUnorm; break;
        default: return nil;
    }
    if (block==4 && !_device.supportsBCTextureCompression) return nil;
    unsigned mips=1+((t[3]>>16)&15);
    if (mips>32-__builtin_clz(w|h)) return nil;
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:mips>1];
    unsigned layers=t[3]>>28==11 ? 6 : t[3]>>28==13 ? 1+(t[4]&8191) : 1;
    if (layers>64) return nil;
    if (layers>1) {
        desc.textureType=MTLTextureType2DArray;
        desc.arrayLength=layers;
    }
    desc.mipmapLevelCount=mips;
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageShaderRead;
    static const MTLTextureSwizzle channels[]={MTLTextureSwizzleZero,MTLTextureSwizzleOne,
        MTLTextureSwizzleZero,MTLTextureSwizzleZero,MTLTextureSwizzleRed,MTLTextureSwizzleGreen,
        MTLTextureSwizzleBlue,MTLTextureSwizzleAlpha};
    desc.swizzle=MTLTextureSwizzleChannelsMake(channels[t[3]&7],channels[(t[3]>>3)&7],
                                              channels[(t[3]>>6)&7],channels[(t[3]>>9)&7]);
    image=[_device newTextureWithDescriptor:desc];
    if (!image) return nil;
    const unsigned tiles=(pitch+7)/8;
    const NSUInteger gpuSize=(NSUInteger)tiles*((h+7)/8)*256;
    const BOOL gpuEligible=(_ps4DetileGPU || _ps4DetileStats) && tile==13 && fmt==10 && layers==1 && mips==1 && gpuSize>=256*1024 &&
        gpuSize<=8*1024*1024 && !surface && !(readEpoch&1);
    unsigned result=6;
    if (gpuEligible && _ps4DetileGPU)
        result=[self g3UploadMaterial:image address:address size:gpuSize width:w height:h tiles:tiles];
    uint64_t cpuStart=_ps4DetileStats && result ? clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) : 0;
    const uintptr_t payloadStart=address;
    if (gpuEligible && _ps4DetileStats) { eligible++; reasons[result]++; }
    if (!result) {
        address+=gpuSize;
        if (_ps4DetileStats) gpuBytes+=(uint64_t)w*h*4;
    } else if (tiled2D) {
        // A transfer can cover just the visible part of the last row.
        // The subsequent shader sees the whole padded allocation.
        unsigned row,size;
        if (!g3_tile_layout(tile,w,h,pitch,32,&row,&size) || size>64u*1024*1024) return nil;
        NSMutableData *tiled=[NSMutableData dataWithLength:size];
        NSMutableData *linear=[NSMutableData dataWithLength:size];
        if (!g3Read(address,tiled.mutableBytes,size)) return nil;
        {
            G3_PHASE_SCOPE(detileTiming,GTDetile);
            if (!g3_tile_copy(tile,w,h,pitch,32,linear.mutableBytes,tiled.mutableBytes,size,0)) return nil;
        }
        {
            G3_PHASE_SCOPE(uploadTiming,GTUpload);
            [image replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:linear.bytes bytesPerRow:row];
        }
#if TARGET_OS_IOS && defined(G3_IOS_FIRST_BATTLE)
        if (phaseMeasure) phasePayload+=(uint64_t)w*h*4;
#endif
        address+=size;
    } else for (unsigned level=0;level<mips;level++) {
        unsigned cols=(w+block-1)/block,rows=(h+block-1)/block;
        unsigned tileColumns=(pitch+8*block-1)/(8*block);
        size_t size=(size_t)tileColumns*((rows+7)/8)*64*bytes;
        if (size>64u*1024*1024) return nil;
        for (unsigned layer=0;layer<layers;layer++) {
            NSMutableData *tiled=[NSMutableData dataWithLength:size];
            if (!g3Read(address,tiled.mutableBytes,size)) return nil;
            NSMutableData *linear=[NSMutableData dataWithLength:cols*rows*bytes];
            const uint8_t *src=tiled.bytes;
            uint8_t *dst=linear.mutableBytes;
            {
                G3_PHASE_SCOPE(detileTiming,GTDetile);
                for (unsigned y=0;y<rows;y++) for (unsigned x=0;x<cols;x++) {
                unsigned tileIndex=(y/8)*tileColumns+x/8;
                unsigned element=64*tileIndex+g3_spread(x)+(g3_spread(y)<<1);
                memcpy(dst+(y*cols+x)*bytes,src+element*bytes,bytes);
                }
            }
            {
                G3_PHASE_SCOPE(uploadTiming,GTUpload);
                [image replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:level slice:layer
                                 withBytes:dst bytesPerRow:cols*bytes bytesPerImage:linear.length];
            }
#if TARGET_OS_IOS && defined(G3_IOS_FIRST_BATTLE)
            if (phaseMeasure) phasePayload+=linear.length;
#endif
            address+=size;
        }
        w=MAX(1,w>>1); h=MAX(1,h>>1); pitch=MAX(w,pitch>>1);
    }
    if (_ps4DetileStats) {
        if (result) { cpuNS+=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-cpuStart; cpuBytes+=address-payloadStart; }
        if (hadObject) repeatBytes+=address-payloadStart;
    }
    // Decode/read code still sees the same data as before, but a texture
    // assembled across a changing address map must not be a persistent hit.
    BOOL tracked=!(readEpoch&1) && readEpoch==runtime_memory_metal_generation() &&
        [_replay cacheSampled:image key:key address:begin bytes:address-begin generation:readEpoch];
#if TARGET_OS_IOS && defined(G3_IOS_FIRST_BATTLE)
    if (phaseMeasure) {
        if (!result) phasePayload+=(uint64_t)w*h*4;
        uint64_t validatedEpoch=runtime_memory_metal_generation();
        g3PhaseMaterialUpload(t,readEpoch==validatedEpoch ? readEpoch : 0,phasePayload,tracked);
    }
#else
    (void)tracked;
#endif
    return image;
}

- (id<MTLSamplerState>)materialSampler:(const uint32_t *)s {
    id<MTLSamplerState> sampler=g3MaterialSampler(&_samplerStates,s);
    if (sampler) return sampler;
    static const MTLSamplerAddressMode address[]={MTLSamplerAddressModeRepeat,MTLSamplerAddressModeMirrorRepeat,
        MTLSamplerAddressModeClampToEdge,MTLSamplerAddressModeMirrorClampToEdge,MTLSamplerAddressModeClampToEdge,
        MTLSamplerAddressModeMirrorClampToEdge,MTLSamplerAddressModeClampToZero,MTLSamplerAddressModeClampToZero};
    MTLSamplerDescriptor *d=[MTLSamplerDescriptor new];
    d.sAddressMode=address[s[0]&7];
    d.tAddressMode=address[(s[0]>>3)&7];
    d.rAddressMode=address[(s[0]>>6)&7];
    if (s[0]&0x7000) d.compareFunction=(s[0]>>12)&7;
    d.magFilter=(s[2]>>20)&1;
    d.minFilter=(s[2]>>22)&1;
    d.mipFilter=MIN(2,(s[2]>>26)&3);
    d.lodMinClamp=(s[1]&0xfff)/256.0f;
    d.lodMaxClamp=((s[1]>>12)&0xfff)/256.0f;
    d.supportArgumentBuffers=YES;
    sampler=[_device newSamplerStateWithDescriptor:d];
    g3MaterialKeepSampler(&_samplerStates,s,sampler);
    return sampler;
}

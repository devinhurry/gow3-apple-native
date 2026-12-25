// SPDX-License-Identifier: GPL-2.0-or-later
// Shared production Screen methods. The Metal 4 owner fixture compiles these
// exact methods with real Replay and controlled physical guest mappings.
- (void)invalidateColorResolveAt:(uintptr_t)address {
    NSNumber *key=@(address);
    [_resolved removeObjectForKey:key];
    [_resolvedSources removeObjectForKey:key];
    [_resolvedEpochs removeObjectForKey:key];
}

- (BOOL)installAdaptiveSurface:(id<MTLTexture>)texture address:(uintptr_t)address bytes:(NSUInteger)extent
                       upgradeable:(BOOL)upgradeable {
    if (!texture || (!G3_SURFACE_GET(address) && G3_SURFACE_COUNT>=96)) return NO;
    // Fresh storage is prepared privately. Neither the render lookup nor
    // its derived records change until the physical index accepts the owner.
    G3TextureContent *content=upgradeable ? [G3TextureContent new] : nil;
    if (content)
        objc_setAssociatedObject(texture,&g3TextureContentTag,content,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    if (![_replay registerTextureTarget:address bytes:extent owner:content]) return NO;
#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutNomination && address==g3ScoutNomination)
        g3ScoutWriter("registration-replaced");
#endif
    G3_SURFACE_PUT(address,texture);
    [self invalidateColorResolveAt:address];
    return YES;
}

#if G3_SHADOW_METADATA_SCOUT
/* Diagnostic wrapper for exact bookkeeping call sites, after encoder end.
 * Does not turn a depth note into a claimed color/pixel write. */
- (void)scoutAttachment:(id<MTLTexture>)texture address:(uintptr_t)address
                  role:(const char *)role pass:(unsigned)pass load:(int)load store:(int)store {
    if(!texture || !address || !g3ScoutNomination || g3ScoutNominationFrame!=g3ShadowScoutOutput()) return;
    const BOOL sameAddress=address==g3ScoutNomination;
    const BOOL sameRoot=g3ScoutRoot && g3TextureRoot(texture)==g3ScoutRoot;
    const G3ShadowAttachmentMatch match=g3_shadow_attachment_match(sameAddress,sameRoot);
    if(match==G3ShadowAttachNone) return;
    const unsigned event=g3ScoutEffectNext();
    if(!event) return;
    const G3TextureTargetStamp zero={0};
    G3TextureTargetStamp stamp=zero;
    const BOOL known=[_replay shadowObservedStamp:&stamp address:address];
    G3TextureContent *content=g3TextureContent(texture);
    fprintf(stderr,"feet-effect id=%u kind=bookkeeping frame=%u order=%u pass=%u role=%s match=%u "
            "load=%d store=%d map_known=%u generation=%llu last_submit=%llu epoch_known=%u epoch=%llu completeness=unknown\n",
            event,g3ShadowScoutOutput(),g3ScoutOrder,pass,role,(unsigned)match,load,store,known,
            (unsigned long long)stamp.map,(unsigned long long)stamp.lastWrite,content!=nil,
            (unsigned long long)(content ? content->epoch : 0));
}
#endif

// Store completion is independent of the optional view-upgrade feature.
// A video slot has its own lifetime and does not own a guest surface entry.
- (void)noteColorWrite:(id<MTLTexture>)texture address:(uintptr_t)address {
    if (!texture || !address) return;
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
    if(g3GaiaBenchEnabled() && g3ScoutNomination &&
       (address==g3ScoutNomination || g3TextureRoot(texture)==g3ScoutRoot)) {
        g3ScoutProducerEffect=0;
        if(g3GaiaBenchProduced) g3GaiaBenchGroundChanged();
    }
    if(g3GaiaBenchDepth && g3TextureRoot(texture)==g3TextureRoot(g3GaiaBenchDepth))
        g3GaiaBenchStencilChanged=YES;
#endif
#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutNomination && !g3ScoutOwnedStore &&
       (address==g3ScoutNomination || (g3ScoutRoot && g3TextureRoot(texture)==g3ScoutRoot)))
        g3ScoutWriter("color-or-depth-store");
#endif
    [self invalidateColorResolveAt:address];
    G3TextureContent *content=g3TextureContent(texture);
    if (content) ++content->epoch;
    [_replay storedTextureTarget:address owner:content];
#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutNominationFrame && g3ScoutNominationFrame==g3ShadowScoutOutput() &&
       g3ScoutRoot && g3TextureRoot(texture)==g3ScoutRoot) {
        G3TextureTargetStamp stamp={0};
        g3ScoutProducerEffect=0;
        if(address==g3ScoutNomination && texture.pixelFormat==MTLPixelFormatBGRA8Unorm &&
           texture.sampleCount==2 && [_replay shadowObservedStamp:&stamp address:address] &&
           [_replay validTextureTarget:address owner:content]) {
            g3ScoutProducerEffect=g3ScoutEffectNext();
            g3ScoutProducerStamp=g3ScoutStamp(stamp);
            if(g3ScoutProducerEffect)
                fprintf(stderr,"feet-effect id=%u kind=producer frame=%u order=%u generation=%llu "
                        "last_submit=%llu completeness=unknown\n",
                        g3ScoutProducerEffect,g3ShadowScoutOutput(),g3ScoutOrder,
                        (unsigned long long)stamp.map,(unsigned long long)stamp.lastWrite);
        }
    }
#endif
}
- (BOOL)validColorSource:(id<MTLTexture>)source address:(uintptr_t)address {
    if (!source) return NO;
    unsigned slot=gow3_ios_slot(address);
    if (slot<16) return source==_targets[slot];
    id<MTLTexture> entry=G3_SURFACE_GET(address);
    return entry && g3TextureRoot(entry)==g3TextureRoot(source) &&
        [_replay validTextureTarget:address owner:g3TextureContent(source)];
}
- (BOOL)validColorResolve:(NSNumber *)key source:(id<MTLTexture>)source {
    if (_textureUsageMode!=G3TextureAdaptive || !g3TextureContent(source)) return YES;
    G3TextureContent *content=g3TextureContent(source);
    return [_resolvedSources objectForKey:key]==source && _resolvedEpochs[key].unsignedLongLongValue==content->epoch &&
        [self validColorSource:source address:key.unsignedLongLongValue];
}
- (BOOL)resolvedInputValid:(uintptr_t)address {
    if (_textureUsageMode!=G3TextureAdaptive) return YES;
    unsigned slot=gow3_ios_slot(address);
    id<MTLTexture> source=slot<16 ? _targets[slot] : G3_SURFACE_GET(address);
    return source && [self validColorResolve:@(address) source:source];
}

- (id<MTLTexture>)adaptiveUpgradeView:(id<MTLTexture>)value address:(uintptr_t)address format:(MTLPixelFormat)format
                               swizzle:(BOOL)swizzle {
    id<MTLTexture> old=g3TextureRoot(value);
    G3TextureTargetStamp first,owner;
    if (!g3TextureContent(old) || !g3TextureUpgradeEligible(old) ||
        !g3TextureKnownUsageView(old.pixelFormat,format) ||
        ![_replay textureTargetStamp:&first address:address])
        return nil;
    // Land already recorded writes before freezing the generations. Closing
    // the old pass can advance lastWrite; that is the required producer, not
    // a competing mapping or invalidation. The copy follows it on this queue.
    NSError *endError=nil;
    if (![self finishGeometry:G3Hazard error:&endError] ||
        g3TextureRoot(G3_SURFACE_GET(address))!=old ||
        ![_replay textureTargetStamp:&owner address:address] ||
        first.lo!=owner.lo || first.hi!=owner.hi || first.map!=owner.map || first.content!=owner.content)
        return nil;
    NSMutableArray<id<MTLTexture>> *aliases=[NSMutableArray array];
    NSMutableArray<NSNumber *> *keys=[NSMutableArray array];
    NSMutableArray<NSNumber *> *slots=[NSMutableArray array];
    // Only run on an actual new usage, not on a draw or normal view hit.
    // Snapshot all names sharing the actual root (never alias by VA alone).
    for (uint32_t i=0;i<_surfaceMap.cap;++i) {
        id<MTLTexture> entry=(__bridge id)_surfaceMap.vals[i];
        if (!entry || g3TextureRoot(entry)!=old) continue;
        uintptr_t key;
        memcpy(&key,_surfaceMap.keys+(size_t)i*sizeof(key),sizeof(key));
        G3TextureTargetStamp stamp;
        if (![_replay textureTargetStamp:&stamp address:key] || memcmp(&owner,&stamp,sizeof(stamp)))
            return nil;
        [aliases addObject:entry];
        [keys addObject:@(key)];
        [slots addObject:@(i)];
    }
    if (![keys containsObject:@(address)]) return nil;
    const void *const slotsBase=_surfaceMap.vals;
    // Fail closed on unknown content or concurrent physical mapping changes.
    // Partial overlaps keep existing region invalidation, not a shared-root rename.
    return g3TextureUpgradeView(value,format,aliases,^id<MTLTexture>(MTLTextureDescriptor *d) {
        return [self->_device newTextureWithDescriptor:d];
    },^id<MTLTexture>(id<MTLTexture> t,MTLPixelFormat f) {
        return swizzle ? g3BGR(t,f) : t.pixelFormat==f ? t : [t newTextureViewWithPixelFormat:f];
    },^BOOL {
        if (self->_surfaceMap.vals!=slotsBase) return NO;
        for (NSUInteger i=0;i<keys.count;++i) {
            uintptr_t key=keys[i].unsignedLongLongValue,actualKey;
            uint32_t slot=slots[i].unsignedIntValue;
            memcpy(&actualKey,self->_surfaceMap.keys+(size_t)slot*sizeof(key),sizeof(actualKey));
            G3TextureTargetStamp stamp;
            if (actualKey!=key || (__bridge id)self->_surfaceMap.vals[slot]!=aliases[i] ||
                ![self->_replay textureTargetStamp:&stamp address:key] || memcmp(&owner,&stamp,sizeof(stamp))) return NO;
        }
        return keys.count!=0;
    },^BOOL (id<MTLTexture> before,id<MTLTexture> after,NSArray *pins) {
        NSError *error=nil;
        if (![self->_replay begin:&error]) return NO;
        id<MTL4CommandBuffer> cmds=self->_replay.commands;
        id<MTLResidencySet> residency=self->_replay.residency;
        objc_setAssociatedObject(after,&g3TextureContentTag,g3TextureContent(before),OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        if (!g3TextureCopyUsageUpgrade(cmds,residency,before,after)) return NO;
        // Even an aborted publication has encoded a copy. This flight keeps
        // both generations and all views alive through actual GPU completion.
        [self->_replay encoded:[pins arrayByAddingObjectsFromArray:@[cmds,residency]]];
        return YES;
    },^(id<MTLTexture> root,NSArray *next) {
        // Single existing owner thread. No external callback, mapping change,
        // resource allocation or detection of new aliases inside publication.
        for (NSUInteger i=0;i<keys.count;++i) {
            g3SurfaceMapReplaceSlot(&self->_surfaceMap,slots[i].unsignedIntValue,next[i]);
            [self invalidateColorResolveAt:keys[i].unsignedLongLongValue];
        }
        ++self->_textureUpgrades;
        self->_textureUpgradeAliases+=keys.count;
        self->_textureUpgradeBytes+=root.width*root.height*4; // production root is one 2D plane
    });
}

- (id<MTLTexture>)colorView:(id<MTLTexture>)texture address:(uintptr_t)address
                    format:(MTLPixelFormat)format swizzle:(BOOL)swizzle {
    if (!texture) return nil;
    if (![self validColorSource:texture address:address]) return nil;
    if (_textureUsageMode==G3TextureAdaptive && g3TextureContent(texture)) {
        id<MTLTexture> root=g3TextureRoot(texture);
        if (tex_need_pfv(root.pixelFormat,format) && !(root.usage&MTLTextureUsagePixelFormatView)) {
            id<MTLTexture> view=[self adaptiveUpgradeView:texture address:address format:format swizzle:swizzle];
            if (!view) ++_textureUpgradeRejected;
            return view;
        }
    }
    return swizzle ? g3BGR(texture,format) : texture.pixelFormat==format ? texture :
        [texture newTextureViewWithPixelFormat:format];
}

- (id<MTLTexture>)exposureView:(id<MTLTexture>)source address:(uintptr_t)address
                         width:(unsigned)width height:(unsigned)height {
    if (source.pixelFormat!=MTLPixelFormatRG16Float || source.textureType!=MTLTextureType2D ||
        source.width!=width || source.height!=height || source.sampleCount!=1 ||
        ![self validColorSource:source address:address]) return nil;
    return [source newTextureViewWithPixelFormat:MTLPixelFormatRG16Float textureType:MTLTextureType2D
                     levels:NSMakeRange(0,1) slices:NSMakeRange(0,1)
                    swizzle:MTLTextureSwizzleChannelsMake(MTLTextureSwizzleGreen,MTLTextureSwizzleRed,
                                                         MTLTextureSwizzleZero,MTLTextureSwizzleOne)];
}

- (id<MTLTexture>)surface:(const G3Draw *)draw policy:(unsigned)policy {
    MTLPixelFormat format = draw->depth_samples ? MTLPixelFormatDepth32Float_Stencil8 :
        draw->format == 0x61714 ? MTLPixelFormatRG16Float :
        draw->format == 0x60710 ? MTLPixelFormatR32Float :
        draw->format == 0x28e28 ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
    unsigned guest = draw->depth_samples ?: draw->color_samples;
    NSUInteger samples=hostSamples(guest,_singleSample);
    id<MTLTexture> prior=G3_SURFACE_GET(draw->address),target=prior;
    // Registration and invalidation use the same physical index on both OSes.
    if (prior) {
        BOOL valid=[self validColorSource:prior address:draw->address];
        if (!valid && !(policy & (G3SurfaceDiscardStale|G3SurfaceReplace))) return nil;
        if (!valid || (policy&G3SurfaceReplace)) target=nil;
    }
    if (_singleSample && [_twoSampleSurfaces containsObject:@(draw->address)]!=(guest==2)) target=nil;
    if (target.width == draw->width && target.height == draw->height &&
        target.pixelFormat == format && target.sampleCount == samples) {
        if (_traceFetch) ++_textureReused;
        if (draw->depth_samples) _stencilAddresses[@(draw->address)] = @(draw->stencil_address);
        return target;
    }
    BOOL occupied=prior!=nil;
    if (![_device supportsTextureSampleCount:samples] || (!occupied && G3_SURFACE_COUNT >= 96)) return nil;
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                            width:draw->width height:draw->height mipmapped:NO];
    desc.storageMode = MTLStorageModePrivate;
    desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    desc.usage |= MTLTextureUsagePixelFormatView;
    if (format==MTLPixelFormatRG16Float && draw->width==1 && draw->height==1)
        desc.storageMode=MTLStorageModeShared;
    if (samples>1) {
        desc.textureType = MTLTextureType2DMultisample;
        desc.sampleCount = samples;
    }
    NSUInteger extent;
    if (!g3TextureSurfaceBytes(draw->width,draw->height,guest,&extent)) return nil;
    desc.usage=g3TextureUsageForSurface(_textureUsageMode,_textureApple5,desc,draw->depth_samples!=0);
    target = [_device newTextureWithDescriptor:desc];
    if (target) {
        BOOL minimal=!(target.usage&MTLTextureUsagePixelFormatView);
        if (_textureUsageMode==G3TextureAdaptive) {
            if (![self installAdaptiveSurface:target address:draw->address bytes:extent upgradeable:minimal])
                return nil;
        } else
        {
            if (![_replay registerTextureTarget:draw->address bytes:extent owner:nil]) return nil;
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
            if(g3GaiaBenchEnabled() && draw->address==g3ScoutNomination) g3ScoutProducerEffect=0;
#endif
            G3_SURFACE_PUT(draw->address,target);
            [self invalidateColorResolveAt:draw->address];
        }
        if (_traceFetch || _textureUsageTrace) { ++_textureAllocated; _textureMinimal+=minimal; }
        if (_textureUsageTrace && _textureAllocated<=192)
            printf("G3 texuse alloc %lux%lu format=%lu usage=%lu storage=%lu samples=%lu parent=%d minimal=%d\n",
                   target.width,target.height,(NSUInteger)target.pixelFormat,(NSUInteger)target.usage,
                   (NSUInteger)target.storageMode,target.sampleCount,target.parentTexture!=nil,minimal);
        if (_singleSample) {
            if (guest==2) [_twoSampleSurfaces addObject:@(draw->address)];
            else [_twoSampleSurfaces removeObject:@(draw->address)];
        }
        _stencilAddresses[@(draw->address)] = draw->depth_samples ? @(draw->stencil_address) : nil;
    }
    return target;
}

- (id<MTLTexture>)surface:(const G3Draw *)draw {
    unsigned policy=0;
    // Non-geometry color will Clear unless one of the three Load cases
    // below applies. Non-geometry depth is an explicit later depth clear.
    if (!draw->context && !draw->depth_sync && (draw->depth_samples ||
        (!draw->texture && !draw->post_blend && draw->vertex_count!=2)))
        policy=G3SurfaceDiscardStale;
    return [self surface:draw policy:policy];
}

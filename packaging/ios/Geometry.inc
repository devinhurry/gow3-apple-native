// SPDX-License-Identifier: GPL-2.0-or-later
// Included in G3Screen. Read the GSR2 layout (ShaderCatalog) paired with the
// compiled Metal function. Static recipes describe locations, never live addresses.

static BOOL g3Read(uintptr_t address,void *out,size_t length) {
    if (!address || !length || length>64u*1024*1024) return NO;
    return runtime_memory_metal_snapshot(address,out,length)!=0;
}

static uintptr_t g3Address(const uint32_t *desc) {
    return desc[0] | ((uintptr_t)(desc[1]&255)<<32);
}

static uint64_t g3Word(const uint8_t *p) {
    uint64_t value;
    memcpy(&value,p,8);
    return value;
}

#include "LiveShader.h"
#include "VertexInput.h"
#if G3_AIR_GLYPH_PS_ABI
#include "AirTitleFragmentAux.h"
static _Thread_local unsigned airTitleAuxRoute;
#endif

static inline BOOL g3LayoutRead(uintptr_t address,void *out,size_t length) {
    G3_PHASE_SCOPE(descTiming,GTLayoutRead);
    G3_PHASE_COUNT(GPLayoutRead,1);
    G3_PHASE_COUNT(GPLayoutBytes,length);
    return g3Read(address,out,length);
}
static inline BOOL g3LayoutReject(const char **failure,const char *detail) {
    if (failure) *failure=detail;
    return NO;
}
static BOOL g3Layout(NSData *recipe,uint64_t program,const uint32_t *ud,G3Stage *stage,
                     const uint8_t *fetch,const char **failure) {
    G3_PHASE_SCOPE(layoutTiming,GTLayout);
    G3_PHASE_COUNT(GPLayout,1);
    stage->vertexSGPR=stage->instanceSGPR=-1;
    const uint8_t *p=recipe.bytes;
    unsigned words,count,extended=2;
    const uint8_t *attributes,*descriptors,*classes=NULL;
    if (recipe.length>=16 && (!memcmp(p,"G3P2",4) || !memcmp(p,"G3L2",4))) {
        if (g3Word(p+4)!=program) return g3LayoutReject(failure,"malformed-layout");
        words=p[12]; stage->base=p[14]; count=p[15];
        unsigned resources=p[13], at=0;
        if (recipe.length!=16+resources*4+count*10) return g3LayoutReject(failure,"malformed-layout");
        unsigned loaded=0;
        for (unsigned i=0;i<resources;i++) {
            const uint8_t *row=p+16+i*4;
            unsigned slot=row[1], start=row[2]|(row[3]<<8), size=row[0]==1 ? 8 : 4;
            if (at+size>192) return g3LayoutReject(failure,"malformed-layout");
            if (slot==255) {
                if (start+size>16) return g3LayoutReject(failure,"malformed-layout");
                memcpy(stage->descriptors+at,ud+start,size*4);
            } else {
                // A G3L2/G3P2 table can interleave 4- and 8-word descriptors.
                // Snapshot only consecutive words in the same guest table.
                // A gap, inline descriptor or different base ends the read.
                if (slot>14) return g3LayoutReject(failure,"malformed-layout");
                if (i>=loaded) {
                    unsigned span=size;
                    for (loaded=i+1;loaded<resources;loaded++) {
                        const uint8_t *next=p+16+loaded*4;
                        if (next[1]!=slot || (unsigned)(next[2]|(next[3]<<8))!=start+span) break;
                        span+=next[0]==1 ? 8 : 4;
                    }
                    if (at+span>192) return g3LayoutReject(failure,"malformed-layout");
                    if (!g3LayoutRead(g3Address(ud+slot)+start*4,stage->descriptors+at,span*4)) {
                        return g3LayoutReject(failure,"descriptor-unmapped");
                    }
                }
            }
            if (!row[0] && stage->buffers<12) stage->bufferAt[stage->buffers++]=at;
            else if (row[0]==1 && stage->images<12) stage->imageAt[stage->images++]=at;
            else if (row[0]==2 && stage->samplers<12) stage->samplerAt[stage->samplers++]=at;
            else return g3LayoutReject(failure,"malformed-layout");
            at+=size;
        }
        descriptors=NULL;
        stage->mapped=YES;
        attributes=p+16+resources*4;
        classes=attributes+count*9;
    } else {
        if (recipe.length<48 || memcmp(p,"GSR2\2\0\0\0",8) || g3Word(p+16)!=program ||
            g3Word(p+8)!=((352ull<<32)|288) || g3Word(p+40)>128) return g3LayoutReject(failure,"malformed-layout");
        words=(unsigned)g3Word(p+40);
        descriptors=p+48;
        // Neutral descriptors, walker metadata, binding bases, runtime state, bitset.
        unsigned at=48+words*4+16+12+288;
        if (recipe.length<at+8+128+8 || g3Word(p+at)!=128) return g3LayoutReject(failure,"malformed-layout");
        stage->base=(uint32_t)g3Word(p+48+words*4+16+4);
        at+=8+128;
        count=0;
        attributes=NULL;
        if (g3Word(p+at)) {
            if (g3Word(p+at)!=40 || recipe.length<at+22 || g3Word(p+at+14)>12) return g3LayoutReject(failure,"malformed-layout");
            stage->vertexSGPR=(int8_t)p[at+12];
            stage->instanceSGPR=(int8_t)p[at+13];
            count=(unsigned)g3Word(p+at+14);
            if (recipe.length<at+22+count*9) return g3LayoutReject(failure,"malformed-layout");
            attributes=p+at+22;
            if (recipe.length<at+22+count*9+8+count*12 || g3Word(attributes+count*9)!=count) return g3LayoutReject(failure,"malformed-layout");
            classes=attributes+count*9+8;
        }
    }
    if (words<16 || (!stage->mapped && (words>128 || words%4)) || count>12 || extended>14) return g3LayoutReject(failure,"malformed-layout");
    if (fetch && fetch[4]!=count) return g3LayoutReject(failure,"malformed-layout");
    stage->attributeCount=count;
    unsigned fetched=0;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *attr=attributes+i*9;
        if (attr[0]!=i || attr[3]>14 || attr[5] || attr[6] || attr[7] || attr[8]) return g3LayoutReject(failure,"malformed-layout");
        if (i>=fetched) {
            for (fetched=i+1;fetched<count;fetched++) {
                const uint8_t *next=attributes+fetched*9;
                if (next[3]!=attr[3] || next[4]!=attr[4]+4*(fetched-i) ||
                    next[5] || next[6] || next[7] || next[8]) break;
            }
            if (!g3LayoutRead(g3Address(ud+attr[3])+4*attr[4],stage->attributes+i,
                        sizeof(stage->attributes[0])*(fetched-i))) {
                return g3LayoutReject(failure,"attribute-unmapped");
            }
        }
        if (fetch) {
            if (!g3InputMatches(fetch+5+9*i,stage->attributes[i][3])) stage->incompatible=1;
            continue;
        }
        unsigned nf=(stage->attributes[i][3]>>12)&7;
        unsigned actual=nf==4 ? 2 : nf==5 ? 1 : 0;
        if (classes && classes[stage->mapped ? i : i*12+4]!=actual) stage->incompatible=1;
    }
    if (stage->mapped) return YES;
    memcpy(stage->descriptors,ud,64);
    if (words>16 && !g3LayoutRead(g3Address(ud+extended),stage->descriptors+16,(words-16)*4)) {
        return g3LayoutReject(failure,"descriptor-unmapped");
    }
    for (unsigned i=0;i<words;i+=4) {
        uint32_t desc[4];
        memcpy(desc,descriptors+i*4,16);
        if (!(desc[0]|desc[1]|desc[2]|desc[3])) continue;
        if (desc[3]>>31) {
            if (stage->images>=12 || i+8>words) return g3LayoutReject(failure,"malformed-layout");
            stage->imageAt[stage->images++]=i;
            i+=4;
        } else if (desc[0]==1 && desc[3]) {
            if (stage->buffers>=12) return g3LayoutReject(failure,"malformed-layout");
            stage->bufferAt[stage->buffers++]=i;
        } else {
            if (stage->samplers>=12) return g3LayoutReject(failure,"malformed-layout");
            stage->samplerAt[stage->samplers++]=i;
        }
    }
    // GSR2 lists descriptors in guest word order. The distortion fragment
    // samples the displacement map first, then the scene at the offset UV.
    // Both are float 2D textures, so Metal reflection cannot detect a swap.
    if (program==0x319ffaed2c57cdc8ULL) {
        if (words!=32 || stage->images!=2 || stage->samplers!=2 || stage->buffers!=1 ||
            stage->imageAt[0]!=4 || stage->samplerAt[0]!=12 ||
            stage->imageAt[1]!=16 || stage->samplerAt[1]!=24 || stage->bufferAt[0]!=28)
            return g3LayoutReject(failure,"malformed-layout");
        stage->imageAt[0]=16;
        stage->samplerAt[0]=24;
        stage->imageAt[1]=4;
        stage->samplerAt[1]=12;
    }
    return YES;
}

static MTLVertexFormat g3VertexFormat(uint32_t format) {
    switch (((format>>15)&15)*16 + ((format>>12)&7)) {
        case 0x27: return MTLVertexFormatHalf;
        case 0x30: return MTLVertexFormatUChar2Normalized;
        case 0x31: return MTLVertexFormatChar2Normalized;
        case 0x47: return MTLVertexFormatFloat;
        case 0x50: return MTLVertexFormatUShort2Normalized;
        case 0x51: return MTLVertexFormatShort2Normalized;
        case 0x57: return MTLVertexFormatHalf2;
        case 0x20: return MTLVertexFormatUShortNormalized;
        case 0x21: return MTLVertexFormatShortNormalized;
        case 0xa0: return MTLVertexFormatUChar4Normalized;
        case 0xa1: return MTLVertexFormatChar4Normalized;
        case 0x54: return MTLVertexFormatUShort2;
        case 0x55: return MTLVertexFormatShort2;
        case 0xa5: return MTLVertexFormatChar4;
        case 0xc4: return MTLVertexFormatUShort4;
        case 0xc5: return MTLVertexFormatShort4;
        case 0xa4: return MTLVertexFormatUChar4;
        case 0xb7: return MTLVertexFormatFloat2;
        case 0xc0: return MTLVertexFormatUShort4Normalized;
        case 0xc1: return MTLVertexFormatShort4Normalized;
        case 0xc7: return MTLVertexFormatHalf4;
        case 0xd7: return MTLVertexFormatFloat3;
        case 0xe7: return MTLVertexFormatFloat4;
    }
    return MTLVertexFormatInvalid;
}

static MTLBlendFactor g3Factor(unsigned x) {
    if (x==6 || x==7) return MTLBlendFactorDestinationAlpha+x-6;
    if (x==8 || x==9) return MTLBlendFactorDestinationColor+x-8;
    if (x<=10) return x;
    if (x==13 || x==14) return MTLBlendFactorBlendColor+(x-13);
    if (x==19 || x==20) return MTLBlendFactorBlendAlpha+(x-19);
    return (MTLBlendFactor)NSUIntegerMax;
}

static BOOL g3Blend(MTL4RenderPipelineColorAttachmentDescriptor *a,uint32_t control,uint32_t mask) {
    // These color buffers use the alternate BGR export order. Swap the
    // red and blue mask bits along with the shader's component mapping.
    a.writeMask=((mask&7)<<1)|((mask&8)>>3);
    if (!(control&(1u<<30))) return YES;
    unsigned rgb=control&0xffff, alpha=(control&(1u<<29)) ? control>>16 : rgb;
    if (g3Factor(rgb&31)==NSUIntegerMax || g3Factor((rgb>>8)&31)==NSUIntegerMax ||
        g3Factor(alpha&31)==NSUIntegerMax || g3Factor((alpha>>8)&31)==NSUIntegerMax) return NO;
    static const MTLBlendOperation ops[]={MTLBlendOperationAdd,MTLBlendOperationSubtract,MTLBlendOperationMin,
                                          MTLBlendOperationMax,MTLBlendOperationReverseSubtract};
    if (((rgb>>5)&7)>4 || ((alpha>>5)&7)>4) return NO;
    a.blendingState=MTL4BlendStateEnabled;
    a.rgbBlendOperation=ops[(rgb>>5)&7];
    a.alphaBlendOperation=ops[(alpha>>5)&7];
    a.sourceRGBBlendFactor=g3Factor(rgb&31);
    a.destinationRGBBlendFactor=g3Factor((rgb>>8)&31);
    a.sourceAlphaBlendFactor=g3Factor(alpha&31);
    a.destinationAlphaBlendFactor=g3Factor((alpha>>8)&31);
    return YES;
}

#include "Material.inc"

// Constants and mutable descriptors are snapshots at replay. Large vertex
// and index streams can refer directly to the guest's shared backing until
// its completion event. Fragmented and unaligned ranges use the slot arena.
- (G3Range)snapshot:(uintptr_t)address bytes:(NSUInteger)bytes {
    G3Range view=[_replay allocate:bytes];
    if (!view.contents) return view;
    if (address) {
        G3_PHASE_COUNT(GPSnapshotRead,1);
        G3_PHASE_COUNT(GPSnapshotBytes,bytes);
        if (!g3Read(address,view.contents,bytes)) return (G3Range){0};
    }
    G3_PHASE_COUNT(GPZeroBytes,address ? (view.length>bytes ? view.length-bytes : 0) : view.length);
    if (!address) memset(view.contents,0,view.length);
    else if (view.length>bytes) memset((uint8_t *)view.contents+bytes,0,view.length-bytes);
    return view;
}
- (G3Range)stream:(uintptr_t)address bytes:(NSUInteger)bytes {
    // Null GCN vertex descriptors are read-only. Mutable constant data
    // and padded snapshots must continue to use distinct allocations.
    if (!address) return [_replay zeroVertexRange:bytes];
    G3Range view=[_replay guestRange:address bytes:bytes];
    return view.contents ? view : [self snapshot:address bytes:bytes];
}

static _Thread_local struct { unsigned line,op,index; int expected,actual; } g3IndexedDiagnostic;
static BOOL g3BindError(G3Stage *stage,unsigned line,NSUInteger index) {
    g3IndexedDiagnostic=(__typeof__(g3IndexedDiagnostic)){line,2,(unsigned)index,-1,-1};
    g3RenderLog("gnm-stage-binding-error line=%u index=%lu buffers=%u images=%u samplers=%u base=%u mapped=%u",
                  line,(unsigned long)index,stage->buffers,stage->images,stage->samplers,stage->base,(unsigned)stage->mapped);
    fprintf(stderr,"GNM binding failed Geometry.inc:%u binding=%lu buffers=%u images=%u samplers=%u base=%u mapped=%d\n",
            line,(unsigned long)index,stage->buffers,stage->images,stage->samplers,stage->base,stage->mapped);
    return NO;
}
#include "BindingPlan.h"

// nxnative ub_snap, limited to small, reflected read-only uniforms. GNM
// has no CPU dirtiness guarantee, so check every input byte on each hit.
// Tail padding is immutable and was zeroed by snapshot:bytes: on the miss.
- (G3Range)uniform:(uintptr_t)address bytes:(NSUInteger)size need:(NSUInteger)need {
    G3UniformSlot *u=&_uniform.slots[g3UniformIndex(address,need)];
    uint64_t generation=runtime_memory_metal_generation();
    BOOL hit=NO;
    if (!(generation&1) && u->generation==generation && u->epoch==_uniform.epoch && u->addr==address && u->len==need && u->copy_len==size) {
        G3_PHASE_SCOPE(compareTiming,GTUniformCompare);
        G3_PHASE_COUNT(GPUniformProbe,1);
        G3_PHASE_COUNT(GPUniformProbeBytes,size);
        hit=runtime_memory_metal_matches(address,u->copy.contents,size);
    }
    if (hit && generation==runtime_memory_metal_generation()) {
        G3_PHASE_COUNT(GPUniformHit,1);
        ++_uniform.hits;
        _uniform.avoided+=need;
        return u->copy;
    }
    ++_uniform.misses;
    G3_PHASE_COUNT(GPUniformMiss,1);
    G3_PHASE_SCOPE(uniformTiming,GTUniformCopy);
    G3_PHASE_COUNT(GPUniformCopy,1);
    G3_PHASE_COUNT(GPUniformCopyBytes,size);
    G3Range view=[self snapshot:size==need ? address : 0 bytes:need];
    if (!view.contents || (size<need && !g3Read(address,view.contents,size))) return (G3Range){0};
    // A remap concurrent with a snapshot is never cached under either map.
    if (!(generation&1) && generation==runtime_memory_metal_generation())
        *u=(G3UniformSlot){address,need,size,_uniform.epoch,generation,view};
    return view;
}

- (BOOL)bindStage:(G3Stage *)stage plan:(NSArray *)plan
            table:(id<MTL4ArgumentTable>)table objects:(NSMutableArray *)objects
              set:(id<MTLResidencySet>)set output:(id<MTLTexture>)base
           cached:(G3Range *)block
           probe:(G3TextureDrawProbe *)probe
{
    G3_PHASE_SCOPE(bindTiming,GTBind);
    G3_PHASE_COUNT(GPBind,1);
    NSData *data=plan[0];
    const G3StagePlan *bindings=data.bytes;
    const G3BindingOp *ops=bindings->ops;
    NSUInteger count=bindings->count;
    const int layout=bindings->auxLayout;
    MTLRenderStages stageMask=table==g_vt ? MTLRenderStageVertex : MTLRenderStageFragment;
    // nxnative encode_args: reuse the immutable block for the same pass
    // and stage. GNM has no NVN binding generation: compare the generated
    // bytes, never skip a guest descriptor, uniform or resource read.
    struct {
        union { G3GuestAux guest; G3GcnAux gcn; };
        uint32_t sizes[64];
    } args={0};
    const float viewport[4]={8192,8192,8192,8192};
    if (layout==G3_AUX_SCENE) {
        memcpy(args.guest.viewport,viewport,sizeof(viewport));
        // Depth-only passes also use the physical-to-logical ratio.
        G3PlayExtent logical=base ? g3LogicalSize(base) : (G3PlayExtent){1,1};
        if (!g3GuestDimensions(&args.guest,base ? base.width : 1,base ? base.height : 1,logical.width,logical.height))
            return g3BindError(stage,__LINE__,UINT_MAX);
    } else if (layout==G3_AUX_GCN) {
        if (stage->flat) memcpy(args.gcn.viewport,stage->viewport,sizeof(stage->viewport));
        else memcpy(args.gcn.viewport,viewport,sizeof(viewport));
    }
    uint32_t *sizes=args.sizes;
    G3Range buffers[12]={};
    unsigned byteCount[12]={};
    NSUInteger minLength[12]={};
    uint32_t unsafeSlots=0;
#if G3_AIR_GLYPH_ROI
    unsigned glyphAlias=UINT_MAX;
    bool glyphAliasAmbiguous=false;
#endif
    for (NSUInteger k=0;k<count;k++) {
        const G3BindingOp *op=ops+k;
        // Reflection may lose constness for a SPIRV-Cross alias. Never
        // share its backing across draws unless the compiler confirms it.
        if (op->used && op->type==MTLBindingTypeBuffer && op->access!=MTLBindingAccessReadOnly &&
            op->index && op->index<=stage->buffers)
            unsafeSlots|=1u<<(op->index-1);
        if (op->nameKind!=G3BindConstant) continue;
        unsigned i=op->number-stage->base;
        if (i>=stage->buffers) return g3BindError(stage,__LINE__,i);
        minLength[i]=op->bufferSize;
        if (stage->mapped || stage->descriptors[stage->bufferAt[i]+3]==0x20077fac) continue;
        for (unsigned j=i+1;j<stage->buffers;j++) {
            if (stage->descriptors[stage->bufferAt[j]+3]!=0x20077fac) continue;
            unsigned tmp=stage->bufferAt[j];
            memmove(stage->bufferAt+i+1,stage->bufferAt+i,(j-i)*sizeof(unsigned));
            stage->bufferAt[i]=tmp;
            break;
        }
    }
    for (unsigned i=0;i<stage->buffers;i++) {
        if ((stage->flatSlots|stage->planeSlots)&(1u<<i)) {
            // PS4Recomp BindResources, GCN_BUFFER_FLATBUF. The SRT walker
            // produced this draw's flattened user data, not a guest V#.
            BOOL planes=(stage->planeSlots&(1u<<i))!=0;
            NSUInteger size=(planes ? 24 : stage->flatWords)*sizeof(uint32_t);
            buffers[i]=[self snapshot:0 bytes:MAX(size,minLength[i])];
            if (!buffers[i].contents) return g3BindError(stage,__LINE__,i);
            memcpy(buffers[i].contents,planes ? stage->clipPlanes : stage->flat,size);
            if (layout==G3_AUX_GCN && !g3GcnBufferSize(&args.gcn,i,size))
                return g3BindError(stage,__LINE__,i);
            byteCount[i]=sizes[1+i]=(uint32_t)size;
            enc_r_args(nil,stageMask,buffers[i].gpuAddress,i+1);
            continue;
        }
        const uint32_t *d=stage->descriptors+stage->bufferAt[i];
        uintptr_t address=g3Address(d);
        NSUInteger stride=(d[1]>>16)&0x3fff;
        NSUInteger size=(stride ?: 1)*d[2];
        // ps4_gnm_draw.mm BindResources treats either a null address or
        // zero records as unbound. Constant aliases still require full
        // allocation size, with zero guest bounds for typed storage reads.
        if (!address || !size) {
            buffers[i]=[self snapshot:0 bytes:MAX(minLength[i],256ul)];
            if (!buffers[i].contents) return g3BindError(stage,__LINE__,i);
            enc_r_args(nil,stageMask,buffers[i].gpuAddress,i+1);
            continue;
        }
        if (d[1]>>31) return g3BindError(stage,__LINE__,i);
        uint32_t limit=(uint32_t)size;
        if (stage->flat) {
            size_t bytes=size;
            if (!g3LiveBufferRange(&address,&bytes,&limit)) return g3BindError(stage,__LINE__,i);
            size=bytes;
        }
        // The compiled constant alias may be larger than this draw's
        // descriptor. Zero the tail and keep the guest bounds for SSBO reads.
        if (_useUniformSnapshots &&
            !(unsafeSlots&(1u<<i)) && MAX(size,minLength[i])<=G3UniformMax) {
            buffers[i]=[self uniform:address bytes:size need:MAX(size,minLength[i])];
        } else {
            G3_PHASE_SCOPE(uniformCopyTiming,GTUniformCopy);
            G3_PHASE_COUNT(GPUniformCopy,1);
            G3_PHASE_COUNT(GPUniformCopyBytes,size);
            if (minLength[i]>size) {
                buffers[i]=[self snapshot:0 bytes:minLength[i]];
                if (!buffers[i].contents) return g3BindError(stage,__LINE__,i);
                G3_PHASE_COUNT(GPSnapshotRead,1);
                G3_PHASE_COUNT(GPSnapshotBytes,size);
                if (!g3Read(address,buffers[i].contents,size)) return g3BindError(stage,__LINE__,i);
            } else buffers[i]=[self snapshot:address bytes:size];
        }
        if (!buffers[i].contents) return g3BindError(stage,__LINE__,i);
        byteCount[i]=size;
        if (probe) {
            if (!(unsafeSlots&(1u<<i))) g3TextureProbeBytes(probe,buffers[i].contents,size);
            else ++probe->omitted;
        }
        sizes[1+i]=size;
        if (layout==G3_AUX_GCN && !g3GcnBufferSize(&args.gcn,i,limit))
            return g3BindError(stage,__LINE__,i);
        enc_r_args(nil,stageMask,buffers[i].gpuAddress,i+1);
    }
    G3MaterialGroup *group=_materialGroups && !probe && stageMask==MTLRenderStageFragment ?
        g3MaterialGroup(_materialGroups,data,stage) : NULL;
    for (NSUInteger k=0;k<count;k++) {
        const G3BindingOp *op=ops+k;
        if (!op->used) continue;
        NSUInteger index=op->index;
        if (op->type==MTLBindingTypeTexture && index<stage->images && op->access==MTLBindingAccessReadOnly) {
            const uint32_t *t=stage->descriptors+stage->imageAt[index];
            if (probe) {
                uint32_t normalized[8];
                memcpy(normalized,t,sizeof(normalized));
                normalized[0]=0; normalized[1]&=~63u; // no guest VA in the comparison
                g3TextureProbeBytes(probe,normalized,sizeof(normalized));
                ++probe->images; // GPU pixels were not read or attested
            }
            id<MTLTexture> texture=nil;
            if (group && group->keys[index] && op->textureType==MTLTextureType2D)
                texture=[self groupMaterial:group->keys[index] descriptor:t];
            if (texture) ++_materialGroups->reused;
            else texture=[self material:t multisample:op->textureType==MTLTextureType2DMultisample];
            if (base && (texture.parentTexture ?: texture)==base) {
                texture=[self readableCopy:texture];
                if ((t[3]&4095)==0xf2e) texture=g3BGR(texture,texture.pixelFormat);
            }
#if G3_PLAY_ASPECT
            if (layout==G3_AUX_SCENE && texture) {
                unsigned w=(t[2]&16383)+1, h=((t[2]>>14)&16383)+1;
                if ((texture.width!=w || texture.height!=h) && g3Matches(texture.parentTexture ?: texture,w,h)) {
                    if (t[3]>>28==14) {
                        // MSAA fetches address physical samples directly.
                        // The translated integer-fetch remap only covers 2D.
                        args.guest.logicalSceneSize=args.guest.sceneSize;
                    } else if (texture.textureType==MTLTextureType2D) {
                        NSUInteger binding=stage->base+stage->buffers+index;
                        if (binding>=128) return g3BindError(stage,__LINE__,index);
                        args.guest.logicalImageSizes[binding]=w|(h<<16);
                    }
                }
            }
#endif
            if (!texture || texture.textureType!=op->textureType) {
                stage->textureMismatch=texture!=nil;
                g3IndexedDiagnostic=(__typeof__(g3IndexedDiagnostic)){__LINE__,1,(unsigned)index,(int)op->textureType,
                    texture ? (int)texture.textureType : -1};
                g3RenderLog("gnm-stage-texture-error index=%lu expected=%lu actual=%ld guest_type=%u guest_format=%u missing=%u",
                    (unsigned long)index,(unsigned long)op->textureType,texture ? (long)texture.textureType : -1L,
                    t[3]>>28,(t[1]>>20)&63,texture==nil);
                return NO;
            }
#if G3_AIR_NATIVE_UI_BINDINGS
            if (airUiBindingKind)
                fprintf(stderr,"AIR_UI_TEX pair=%u occurrence=%u stage=%u slot=%lu declared=%ux%u pitch=%u format=%#x "
                    "flags=%#x actual=%lux%lu fmt=%lu mips=%lu parent=%u samples=%lu\n",
                    airUiBindingKind,airUiBindingCount[airUiBindingKind-1],(unsigned)stageMask,(unsigned long)index,
                    (t[2]&0x3fff)+1,((t[2]>>14)&0x3fff)+1,((t[4]>>13)&0x3fff)+1,(t[1]>>20)&0x3ff,t[3],
                    (unsigned long)texture.width,(unsigned long)texture.height,(unsigned long)texture.pixelFormat,
                    (unsigned long)texture.mipmapLevelCount,(unsigned)(texture.parentTexture!=nil),(unsigned long)texture.sampleCount);
#endif
#if G3_AIR_GLYPH_ROI
            if(airGlyphVisibleTag && airUiBindingKind==1 && stageMask==MTLRenderStageFragment &&
               index==1 && texture.pixelFormat==MTLPixelFormatR8Unorm && texture.width==256 &&
               texture.height==256 && texture.sampleCount==1 && texture.mipmapLevelCount==1 &&
               !texture.parentTexture) airGlyphBoundAtlas=texture;
#endif
            if (g3TableImage(table,index,texture.gpuResourceID,NO,texture)) {
                [objects addObject:texture];
                [set addAllocation:texture.parentTexture ?: texture];
            }
            continue;
        }
        if (op->type==MTLBindingTypeSampler && index<stage->samplers) {
            if (probe) g3TextureProbeBytes(probe,stage->descriptors+stage->samplerAt[index],4*sizeof(uint32_t));
            id<MTLSamplerState> sampler=group ? group->states[index] : nil;
            if (!sampler) {
                sampler=[self materialSampler:stage->descriptors+stage->samplerAt[index]];
                if (group) group->states[index]=sampler;
            }
#if G3_AIR_NATIVE_UI_BINDINGS
            if (airUiBindingKind) {
                const uint32_t *d=stage->descriptors+stage->samplerAt[index];
                fprintf(stderr,"AIR_UI_SAMP pair=%u occurrence=%u stage=%u slot=%lu addr=%u,%u,%u filters=%u,%u,%u "
                    "cmp=%u lod=%u,%u\n",airUiBindingKind,airUiBindingCount[airUiBindingKind-1],
                    (unsigned)stageMask,(unsigned long)index,d[0]&7,(d[0]>>3)&7,(d[0]>>6)&7,
                    (d[2]>>20)&1,(d[2]>>22)&1,(d[2]>>26)&3,(d[0]>>12)&7,d[1]&0xfff,(d[1]>>12)&0xfff);
            }
#endif
            if (!sampler) return g3BindError(stage,__LINE__,index);
            if (g3TableImage(table,index,sampler.gpuResourceID,YES,sampler)) [objects addObject:sampler];
            continue;
        }
        // SPIRV-Cross coalesces multiple typed reads into a const device
        // void* alias. Reflection loses constness for that pointer type.
        if (op->type==MTLBindingTypeBuffer && stage->mapped && index && index<=stage->buffers &&
            op->nameKind==G3BindSpvAlias) continue;
        if (op->type!=MTLBindingTypeBuffer || op->access!=MTLBindingAccessReadOnly) {
            NSLog(@"Unsupported geometry resource %@ (type=%ld access=%lu index=%lu)",
                  plan[1][k],(long)op->type,(unsigned long)op->access,(unsigned long)index);
            return g3BindError(stage,__LINE__,index);
        }
        if (index==0 || index==25 || index>=16) continue;
        // The live converter explicitly assigned each SSBO its Metal
        // index. Legacy compiler-generated names use different numbering.
        if (stage->flat && index<=stage->buffers) continue;
        if (op->nameKind==G3BindConstant) {
            unsigned i=op->number-stage->base;
            if (i>=stage->buffers || op->bufferSize>buffers[i].length) return g3BindError(stage,__LINE__,i);
#if G3_AIR_GLYPH_ROI
            // The checked variant reflects constant_alias_2 at Metal index
            // 3. Record only the coefficients actually read by the shader.
            if (airGlyphMatrixArm && stageMask==MTLRenderStageVertex && index==3) {
                if(glyphAlias!=UINT_MAX) glyphAliasAmbiguous=true;
                else glyphAlias=i;
            }
#endif
            enc_r_args(nil,stageMask,buffers[i].gpuAddress,index);
        } else if (op->nameKind==G3BindSSBO) {
            unsigned i=op->number-stage->base-1;
            if (i>=stage->buffers) return g3BindError(stage,__LINE__,i);
            enc_r_args(nil,stageMask,buffers[i].gpuAddress,index);
            sizes[index]=byteCount[i];
        } else if (index>stage->buffers) {
            NSLog(@"Missing binding %@ (%lu) with %u buffers",plan[1][k],index,stage->buffers);
            return g3BindError(stage,__LINE__,index);
        }
    }
#if G3_AIR_NATIVE_UI_BINDINGS
    if (airUiBindingKind) {
        const uint32_t scene=layout==G3_AUX_SCENE ? args.guest.sceneSize : 0;
        const uint32_t logical=layout==G3_AUX_SCENE ? args.guest.logicalSceneSize : 0;
        fprintf(stderr,"AIR_UI_AUX pair=%u occurrence=%u stage=%u flat=%u layout=%d scene=%ux%u logical=%ux%u "
            "base=%lux%lu bound=%u/%u/%u\n",airUiBindingKind,airUiBindingCount[airUiBindingKind-1],
            (unsigned)stageMask,(unsigned)(stage->flat!=NULL),
            layout,scene&0xffff,scene>>16,logical&0xffff,logical>>16,
            (unsigned long)base.width,(unsigned long)base.height,stage->buffers,stage->images,stage->samplers);
    }
#endif
#if G3_AIR_GLYPH_ROI
    if (airGlyphMatrixArm && stageMask==MTLRenderStageVertex && layout==G3_AUX_SCENE) {
        // Exact shader SPIRV-Cross AuxData::buf_offsets0.x [23:16] / 4
        // and size table entry 2. No fallback to arbitrary guest descriptors.
        const unsigned baseWord=((args.guest.bufferOffsets[0]>>16)&255u)>>2;
        const unsigned endWord=baseWord+32;
        if (!glyphAliasAmbiguous && glyphAlias<stage->buffers && !stage->flat &&
            endWord<=sizes[2]/sizeof(float) && endWord<=buffers[glyphAlias].length/sizeof(float)) {
            float matrix[16];
            memcpy(matrix,(const uint8_t *)buffers[glyphAlias].contents+(baseWord+16)*sizeof(float),sizeof(matrix));
            bool finite=true;
            for(unsigned k=0;k<16;++k) finite&=isfinite(matrix[k]);
            if (finite) {
                fprintf(stderr,"AIR_NATIVE_GLYPH_MATRIX pair=%u occurrence=%u alias_slot=3 "
                        "buffer_offset_dword=%u bytes=%u coefficients=",airGlyphMatrixArm,
                        airUiBindingCount[airGlyphMatrixArm-1],baseWord,sizes[2]);
                for(unsigned k=0;k<16;++k) fprintf(stderr,"%s%.9g",k?",":"",matrix[k]);
                fputc('\n',stderr);
                // Pair 1 only: audited unskinned input path, not proof
                // that the fragment itself then survives depth or blends.
                if (airGlyphMatrixArm==1 && airGlyphXYValid && baseWord+45<=sizes[2]/sizeof(float) &&
                    baseWord+45<=buffers[glyphAlias].length/sizeof(float)) {
                    uint32_t coefficients[45];float box[4];
                    memcpy(coefficients,(const uint8_t *)buffers[glyphAlias].contents+baseWord*sizeof(float),
                           sizeof(coefficients));
                    const bool projected=airGlyphProject(coefficients,airGlyphXY,airGlyphVP,airGlyphClip,box);
                    if (projected) {
                        // Same verified LOAD line in both native canvases.
                        // Outside this range this remains just a geometry receipt.
                        const float offset=base.width==1680 ? 200.0f : 0.0f;
                        if (coefficients[44]==3 && (base.width==1280 || base.width==1680) &&
                            box[0]>=148+offset && box[2]<=200+offset &&
                            box[1]>=251 && box[3]<=274) airGlyphVisibleTag=airUiBindingCount[0];
                        float model[16],bias;
                        memcpy(model,coefficients,sizeof(model));
                        memcpy(&bias,coefficients+40,sizeof(bias));
                        fprintf(stderr,"AIR_NATIVE_GLYPH_MODEL pair=1 occurrence=%u mode=%u bias=%.9g coefficients=",
                                airUiBindingCount[0],coefficients[44],coefficients[44]==3 ? bias : 0.0f);
                        for(unsigned k=0;k<16;++k) fprintf(stderr,"%s%.9g",k?",":"",model[k]);
                        fputc('\n',stderr);
                    }
                    fprintf(stderr,"AIR_NATIVE_GLYPH_CPU_POSITION pair=1 occurrence=%u result=%u model_flag=%u "
                            "mode=%u box=%.6g,%.6g,%.6g,%.6g fragment_unverified=1\n",airUiBindingCount[0],projected,
                            coefficients[36],coefficients[44],projected?box[0]:0,projected?box[1]:0,
                            projected?box[2]:0,projected?box[3]:0);
                }
            }
        } else fprintf(stderr,"AIR_NATIVE_GLYPH_MATRIX pair=%u occurrence=%u unresolved=1 slot_seen=%u sizes2=%u\n",
                       airGlyphMatrixArm,airUiBindingCount[airGlyphMatrixArm-1],
                       glyphAlias<stage->buffers && !glyphAliasAmbiguous,sizes[2]);
    }
#endif
#if G3_AIR_GLYPH_PS_ABI
    if (airTitleAuxRoute && stageMask==MTLRenderStageFragment) {
        if (layout!=G3_AUX_SCENE || stage->flat || !stage->mapped ||
            !g3AirTitleFragmentAux(&args.guest,airTitleAuxRoute,base.width,base.height,
                                   stage->base,stage->buffers,stage->images,stage->samplers))
            return g3BindError(stage,__LINE__,UINT_MAX);
        static _Thread_local unsigned observed[4];
        if (observed[airTitleAuxRoute]<3) {
            ++observed[airTitleAuxRoute];
            fprintf(stderr,"AIR_NATIVE_TITLE_PS_AUX route=%u scene=%#x logical=%#x verified=1\n",
                    airTitleAuxRoute,args.guest.sceneSize,args.guest.logicalSceneSize);
        }
    }
#endif
    G3Range aux=*block;
    if (!aux.contents || memcmp(aux.contents,&args,sizeof(args))) {
        aux=[self snapshot:0 bytes:sizeof(args)];
        if (!aux.contents || aux.length<sizeof(args) || !aux.gpuAddress || aux.gpuAddress%G3_AUX_ALIGNMENT)
            return g3BindError(stage,__LINE__,UINT_MAX);
        memcpy(aux.contents,&args,sizeof(args));
        *block=aux;
    }
    enc_r_args(nil,stageMask,aux.gpuAddress,0);
    enc_r_args(nil,stageMask,aux.gpuAddress+offsetof(__typeof__(args),sizes),25);
    return YES;
}

static MTLStencilDescriptor *g3Stencil(uint32_t bits,unsigned compare,uint32_t mask) {
    static const MTLStencilOperation ops[]={MTLStencilOperationKeep,MTLStencilOperationZero,
        MTLStencilOperationReplace,MTLStencilOperationReplace,MTLStencilOperationReplace,
        MTLStencilOperationIncrementClamp,MTLStencilOperationDecrementClamp,MTLStencilOperationInvert,
        MTLStencilOperationIncrementWrap,MTLStencilOperationDecrementWrap};
    if ((bits&15)>9 || ((bits>>4)&15)>9 || ((bits>>8)&15)>9) return nil;
    MTLStencilDescriptor *st=[MTLStencilDescriptor new];
    st.stencilCompareFunction=compare;
    st.readMask=(mask>>8)&255;
    st.writeMask=(mask>>16)&255;
    st.stencilFailureOperation=ops[bits&15];
    st.depthStencilPassOperation=ops[(bits>>4)&15];
    st.depthFailureOperation=ops[(bits>>8)&15];
    return st;
}

- (BOOL)finishGeometry:(G3Reason)reason error:(NSError **)error {
    if (_pendingDepth && ![self landClear:error]) return NO;
    G3Pass *batch=_pass;
    if (!batch) return YES;
    _pass=nil;
    [_replay breakPass:reason draws:batch.draws];
    if (batch.depth) g3EndDepth(batch.encoder,!batch->stencilOnly,batch.stencil || batch->cleared,!batch->cleared,batch->discardDepth);
    if (_textureUsageTrace)
        g3TextureProbeEnd(batch.encoder,reason,batch.draws,batch->discardDepth);
    g3ProfileEnd(batch.encoder,batch.draws,'R');
    [batch.encoder endEncoding];
    [self noteColorWrite:batch.base address:batch->colorAddress];
#if G3_AIR_GLYPH_ROI
    if (batch.airGlyphSnapshot && batch.draws==1)
        airGlyphFinish(_replay,batch.targetView,batch.airGlyphSnapshot,batch->airGlyphTag);
    airGlyphReadColorAndAtlas(_replay,batch);
    if (batch.airGlyphVisibility && batch->airGlyphVisibilityCount) {
        id<MTLBuffer> result=batch.airGlyphVisibility;
        unsigned n=batch->airGlyphVisibilityCount,anchor=batch->airGlyphVisibilityAnchor;
        unsigned width=batch->airGlyphVisibilityWidth,tag0=batch->airGlyphVisibilityTag[0],
            tag1=batch->airGlyphVisibilityTag[1],tag2=batch->airGlyphVisibilityTag[2];
        [_replay onHorReadback:^{
            const uint64_t *values=result.contents;
            const unsigned tags[]={tag0,tag1,tag2};
            for(unsigned j=0;j<n;++j) fprintf(stderr,
                "AIR_NATIVE_GLYPH_VISIBILITY anchor=%u width=%u occurrence=%u completed=1 samples=%llu color_unverified=1\n",
                anchor,width,tags[j],(unsigned long long)values[j]);
        }];
    }
    if (batch.airGlyphNaturalPass &&
        (batch->airGlyphCandidates[0] || batch->airGlyphCandidates[1] || batch->airGlyphCandidates[2])) {
        fprintf(stderr,"AIR_NATIVE_GLYPH_NATURAL tag=%u draws=%u candidates=%u,%u,%u no_resplit=1\n",
                batch->airGlyphTag,batch.draws,batch->airGlyphCandidates[0],batch->airGlyphCandidates[1],
                batch->airGlyphCandidates[2]);
        airGlyphFinish(_replay,batch.targetView,batch.airGlyphNaturalPass,batch->airGlyphTag);
    }
#endif
#if G3_AIR_NATIVE_HORPLUS_SPOTS
    airHorUpEnd(_replay,batch.airUpSamples,batch.targetView ?: batch.base,batch->colorAddress,
                batch->airUpSerial,NO,"geometry-batch-first",batch->airUpFirstVS,batch->airUpFirstPS,batch->airUpLoad);
#endif
    [self noteColorWrite:batch.secondary address:batch->secondAddress];
    if (!batch->discardDepth && !batch->stencilOnly)
        [self noteColorWrite:batch.depth address:batch->depthAddress];

    // A query can span multiple passes or submissions. Add only the tail
    // not already attached to a ZPASS event in this encoder.
    if (batch.visibility && ![_replay consumeVisibility:batch.draws]) return NO;
    if (batch.visibility && batch.draws>batch->counted &&
        ![_replay visibility:batch.visibility from:batch->visibilityStart+batch->counted
            count:batch.draws-batch->counted event:0]) return NO;
    [_replay encoded:batch.objects];
#if G3_PLAY_ASPECT
    if (batch.base && batch->videoSlot<16 && ![self updateScanout:batch->videoSlot error:error]) return NO;
#endif
    // A long-pass cut continues the same query, arena and queue generation.
    // Keep its partial counts in the ordered post stream. Only a real pass
    // boundary may publish the pending ZPASS words to the guest.
    if (!_pendingDepth && batch.visibility && !_strictWaits && reason!=G3LongPass)
        return [_replay sealVisibility:error];
    if (!_pendingDepth && ![_replay cutAfterEncoder]) return NO;
    return YES;
}

// Start a new encoder if binding the next draw will first require a
// multisample resolve. The resolve cannot be nested in a render encoder.
static BOOL g3NeedsResolve(G3Screen *screen,G3Stage *stage,NSDictionary<NSNumber *,id<MTLTexture>> *resolved,
                           NSSet<NSNumber *> *singleSurfaces) {
    for (unsigned i=0;i<stage->images;i++) {
        const uint32_t *t=stage->descriptors+stage->imageAt[i];
        if ((t[3]>>28)!=14) continue;
        if (((t[1]>>20)&63)!=10) return YES;
        uintptr_t address=((uintptr_t)t[0]|((uintptr_t)(t[1]&63)<<32))<<8;
        // No resolve encoder for a single-sample view. Feedback on the
        // current attachment is handled independently by g3ReadsOutput.
        if (singleSurfaces && [singleSurfaces containsObject:@(address)]) continue;
        MTLPixelFormat format=((t[1]>>26)&15)==9 ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
        if (resolved[@(address)].pixelFormat!=format) return YES;
        if (![screen resolvedInputValid:address]) return YES;
    }
    return NO;
}
static BOOL g3ReadsOutput(G3Stage *stage,uintptr_t output) {
    for (unsigned i=0;i<stage->images;i++) {
        const uint32_t *t=stage->descriptors+stage->imageAt[i];
        if ((((uintptr_t)t[0]|((uintptr_t)(t[1]&63)<<32))<<8)==output) return YES;
    }
    return NO;
}

#if TARGET_OS_OSX
// Mac replay only. Keep failures local for the offline GCN compiler. Capture
// both register windows at the failing draw, plus the PS extended user table
// (s[2:3]). Never follow arbitrary register pairs or package this snapshot.
static void g3CaptureMissing(const G3Draw *draw) {
    const char *enabled=getenv("G3_CAPTURE_MISSING");
    if (!enabled || strcmp(enabled,"1")) return;
    NSString *path=[NSString stringWithFormat:@"missing-%016llx-%016llx.regs",draw->vs,draw->ps];
    NSMutableData *data=[NSMutableData dataWithBytes:draw->context length:0x400*sizeof(uint32_t)];
    [data appendBytes:draw->shader length:0x400*sizeof(uint32_t)];
    uint32_t table[128];
    uintptr_t address=g3Address(draw->shader+0xc+2);
    if (g3Read(address,table,sizeof(table))) [data appendBytes:table length:sizeof(table)];
    if (![data writeToFile:path atomically:YES]) NSLog(@"Cannot write %@",path);
}
#endif

// On an unsupported draw identify the failing check without logging
// successful draws, raw guest buffers or a generic null NSError.
#include "PassLookahead.h"

static BOOL g3DrawError(const G3Draw *draw,unsigned line) {
    const uint32_t *c=draw->context;
    g3RenderLog("gnm-geometry-rejected line=%u vs=%016llx ps=%016llx indices=%u width=%u height=%u format=%x mask=%x control=%x samples=%u",
           line,draw->vs,draw->ps,draw->index_count,draw->width,draw->height,draw->format,
           c[0x8e]&c[0x8f],c[0x200],draw->color_samples);
    fprintf(stderr,"GNM geometry check Geometry.inc:%u vs=%016llx ps=%016llx count=%u "
            "extent=%ux%u format=%x mask=%x control=%x blend=%x,%x depth=%x color=%x second=%x "
            "scissor=%x,%x samples=%u\n",line,draw->vs,draw->ps,draw->index_count,draw->width,
            draw->height,draw->format,c[0x8e]&c[0x8f],c[0x200],c[0x1e0],c[0x1e1],c[0x14],
            c[0x318],c[0x327],c[0xc],c[0xd],draw->color_samples);
    return NO;
}

static const char *g3GeometryShaderReason(BOOL indexed,BOOL anyFunction,BOOL recipe) {
    if (!indexed && !anyFunction) return "missing-program";
    if (!recipe) return "missing-layout";
    return "layout-rejected";
}

- (void)g3LogGeometryShader:(uint64_t)program stage:(const char *)stage record:(G3ShaderRecord *)record
                  detail:(const char *)detail {
    // Look up complete program names only, on the failure path. Compiled
    // functions can exist without recipes (the runtime index is recipe-driven).
    NSSet *guestNames=[NSSet setWithArray:_guest.functionNames];
    BOOL baseFunction=NO,anyFunction=NO;
    for (unsigned k=0;k<32;k++) {
        NSString *name=[NSString stringWithFormat:@"g3_%016llx_%u",(unsigned long long)program,k];
        BOOL found=[_supplementNames containsObject:name] || [guestNames containsObject:name];
        if (k==0) baseFunction=found;
        if (found) { anyFunction=YES; break; }
    }
    BOOL recipe=record && record->recipe[0]!=nil;
    const char *reason=g3GeometryShaderReason(record!=NULL,anyFunction,recipe);
    g3_render_shader_failure(strcmp(stage,"fragment")==0,program,reason,detail);
    g3RenderLog("gnm-geometry-shader-error stage=%s shader=%016llx variant=0 reason=%s detail=%s function=%u any_variant=%u recipe=%u",
                  stage,(unsigned long long)program,reason,
                  detail ?: "no-layout-to-decode",(unsigned)baseFunction,(unsigned)anyFunction,(unsigned)recipe);
}

#include "IndexRangeMemo.h"
static _Thread_local G3IndexRangeMemo g3IndexMemos[16];
static _Thread_local uint64_t g3IndexCalls,g3IndexHits,g3IndexScanned,g3IndexCPU;
#ifdef GOW3_IOS_PLAY
static bool g3LiveRead(void *ctx,uint64_t address,void *out,uint64_t length) {
    return address+length>=address && g3Read(address,out,length);
}

// Same validated stage as before. A persistent entry uses the full accepted
// record identity, never a process-local token as the Metal export name.
- (id<MTLLibrary>)registeredLiveLibrary:(G3LiveResult)live error:(NSError **)error {
    if (!live.token || live.slot>=G3LiveCacheLimit) return nil;
    G3LiveLibrarySlot *slot=_liveLibraries+live.slot;
    if (slot->token==live.token) return slot->library;
    // A token is never reused. After its translator slot retires, no new
    // draw can reach an old exact key, whether on vertex or fragment side.
    // Metal batches independently own their in-flight pipeline states.
    g3DrawPsoRetireToken(_drawLiveKeys,&_drawPipelines,slot->token,g3DropPipeline);
    if (_pipelineCache.acceptsLiveVariants && live.record && live.recordSize) {
        NSData *record=[NSData dataWithBytes:live.record length:live.recordSize];
        NSString *entry=nil;
        id<MTLLibrary> lib=[_pipelineCache liveVariantLibraryForRecord:record entryName:&entry];
        if (lib && entry) {
            slot->token=live.token;
            slot->library=lib;
            slot->psoEntry=entry;
            slot->psoRecord=record;
            slot->psoRecordAccepted=NO;
            slot->psoRestored=live.restoredFromDisk;
            return lib;
        }
    }
    return g3LiveLibrary(_compiler,_liveLibraries,live,error);
}

// Called on the serial GNM worker, before issuing the draw. Do not retain a
// pointer to draw, its PM4 register windows or any descriptor table.
- (id<MTLLibrary>)liveStage:(G3Stage *)stage vertex:(BOOL)vertex draw:(const G3Draw *)draw
                      token:(uint32_t *)token liveSlot:(G3LiveLibrarySlot **)slot error:(NSError **)error {
    if (!_liveShaders) {
        _liveShaders=g3LiveCreate();
    }
    uint64_t program=vertex ? draw->vs : draw->ps;
    char why[512]={0};
    G3LiveResult live={0};
#if TARGET_OS_IOS
    const uint64_t resolveStart=g3HitchStart();
#endif
    const bool resolved=g3LiveResolve(_liveShaders,G3LiveCompileIfMissing,vertex,program,draw->context,draw->shader,
                                      g3LiveRead,NULL,stage,&live,why,sizeof(why));
#if TARGET_OS_IOS
    if (resolveStart) g3HitchStage(resolveStart,vertex ? "live-vs-resolve" : "live-ps-resolve",false,resolved);
#endif
    if (!resolved) {
        NSLog(@"GNM translation failed %016llx %s",(unsigned long long)program,why);
        g3_render_shader_failure(!vertex,program,"translation-failed",NULL);
        return nil;
    }
#if TARGET_OS_IOS
    // The library can require a synchronous Metal compile before PSO timing starts.
    const uint64_t libraryStart=resolveStart && live.slot<G3LiveCacheLimit && _liveLibraries[live.slot].token!=live.token ? g3NxNow() : 0;
#endif
    id<MTLLibrary> library=[self registeredLiveLibrary:live error:error];
#if TARGET_OS_IOS
    if (libraryStart) g3HitchStage(libraryStart,vertex ? "live-vs-library" : "live-ps-library",false,library!=nil);
#endif
    if (!library) {
        g3_render_shader_failure(!vertex,program,"metal-compile-failed",NULL);
        return nil;
    }
    *token=live.token;
    *slot=_liveLibraries+live.slot;
    if (live.translated) NSLog(@"Metal 4 first use %s %016llx token=%u",vertex ? "VS" : "PS",
                               (unsigned long long)program,live.token);
    return library;
}
#endif

- (BOOL)geometry:(const G3Draw *)draw slot:(unsigned)slot error:(NSError **)error {
    const uint32_t *c=draw->context;
    G3ShaderRecord *vs=nvn_hm_get(&_programs,&draw->vs);
    G3ShaderRecord *fs=nvn_hm_get(&_programs,&draw->ps);
    G3Stage vertex={0},fragment={0};
    const char *vertexFailure=NULL,*fragmentFailure=NULL;
    const char **vsDetail=&vertexFailure,**fsDetail=&fragmentFailure;
    id<MTLLibrary> liveVS=nil,livePS=nil;
    uint32_t vsToken=0,psToken=0;
    G3LiveLibrarySlot *vsLiveSlot=NULL,*psLiveSlot=NULL;
    BOOL vertexOK=vs && g3Layout(vs->recipe[0],draw->vs,draw->shader+0x4c,&vertex,vs->fetch[0],vsDetail);
    unsigned variantIndex=0;
    if (vertexOK && vertex.incompatible) {
        for (unsigned k=1;k<32;k++) {
            if (!vs->recipe[k]) continue;
            G3Stage candidate={0};
            if (!g3Layout(vs->recipe[k],draw->vs,draw->shader+0x4c,&candidate,vs->fetch[k],NULL) ||
                candidate.incompatible) continue;
            vertex=candidate;
            variantIndex=k;
            break;
        }
        vertexOK=!vertex.incompatible;
        if (!vertexOK) vertexFailure="vertex-input-incompatible";
    }
    float vp[6];
    memcpy(vp,c+0x10f,sizeof(vp));
    BOOL symmetric=!(c[0x204]&(1u<<19));
    BOOL adjusted=vertexOK && vs->clip[variantIndex]!=nil;
#ifdef GOW3_IOS_PLAY
    if (!vertexOK || (!adjusted && (symmetric || vp[2]>0 || vp[0]<0))) {
        liveVS=[self liveStage:&vertex vertex:YES draw:draw token:&vsToken liveSlot:&vsLiveSlot error:error];
        vertexOK=adjusted=liveVS!=nil;
    }
#endif
#ifdef GOW3_IOS_PLAY
    // Avoid binding a known bad offline view on every draw. The bit only
    // enables a probe. Exact code and live resource specialization must match
    // again, otherwise normal offline selection applies to this draw.
    if (vertexOK && fs && fs->checkLiveFragment) {
        G3LiveResult hit={0};
        G3Stage candidate={0};
        if (g3LiveResolve(_liveShaders,G3LiveLookupOnly,false,draw->ps,draw->context,draw->shader,
                         g3LiveRead,NULL,&candidate,&hit,NULL,0)) {
            livePS=[self registeredLiveLibrary:hit error:NULL];
            if (livePS) {
                fragment=candidate;
                psToken=hit.token;
                psLiveSlot=_liveLibraries+hit.slot;
            }
        }
    }
#endif
    BOOL fragmentOK=livePS || (vertexOK && fs && g3Layout(fs->recipe[0],draw->ps,draw->shader+0xc,&fragment,NULL,fsDetail));
#ifdef GOW3_IOS_PLAY
    if (vertexOK && !fragmentOK) {
        livePS=[self liveStage:&fragment vertex:NO draw:draw token:&psToken liveSlot:&psLiveSlot error:error];
        fragmentOK=livePS!=nil;
    }
#endif
    if (!fragmentOK) {
        if (!vertexOK)
            [self g3LogGeometryShader:draw->vs stage:"vertex" record:vs detail:vs && vs->recipe[0] ? vertexFailure : NULL];
        if (vertexOK && !fragmentOK)
            [self g3LogGeometryShader:draw->ps stage:"fragment" record:fs detail:fs && fs->recipe[0] ? fragmentFailure : NULL];
#if TARGET_OS_OSX
        g3CaptureMissing(draw);
#endif
        NSLog(@"Missing geometry layout %016llx %016llx (%lu recipes)",draw->vs,draw->ps,(unsigned long)_recipes.count);
        return g3DrawError(draw,__LINE__);
    }
#if TARGET_OS_OSX
    if (_traceFetch && !liveVS && !vs->reported[variantIndex]) {
        vs->reported[variantIndex]=YES;
        fprintf(stderr,"Metal 4 fetch %016llx_%u attributes=%u VGT_INDX_OFFSET=%d selectors=",
                draw->vs,variantIndex,vertex.attributeCount,(int32_t)c[0x102]);
        for (unsigned i=0;i<vertex.attributeCount;i++) fprintf(stderr,"%s%03x",i ? "," : "",vertex.attributes[i][3]&4095);
        fputc('\n',stderr);
    }
#endif
    if (vertex.clipDisabled) {
        // The live VS maps screen positions to [-1,+1] in a 16384 viewport.
        // Fold Metal's Y flip into the existing clip function.
        vp[0]=vp[1]=vp[2]=vp[3]=8192.0f;
    }
    if (!adjusted && (symmetric || vp[2]>0 || vp[0]<0)) {
        g3_render_shader_failure(false,draw->vs,"layout-rejected","clip-conversion-missing");
        NSLog(@"No clip-space conversion for %@",vs->name[variantIndex]);
        return g3DrawError(draw,__LINE__);
    }
    unsigned mask=c[0x8e]&c[0x8f];
    unsigned control=c[0x200];
    BOOL color=(mask&15)!=0, stencil=(control&1)!=0;
    BOOL incompleteExposure=draw->format==0x61714;
    if (incompleteExposure && (slot!=16 || mask!=15 || (control&7) ||
        draw->color_samples!=1 || draw->index_count!=1 || draw->index_address ||
        draw->instances!=1 || draw->strip || draw->samples_passed)) return g3DrawError(draw,__LINE__);
    if ((mask&~255u) || (!incompleteExposure && draw->format!=0x28828 && draw->format!=0x28e28))
        return g3DrawError(draw,__LINE__);
    id<MTLTexture> base=nil, target=nil;
    BOOL exposureInitialized=NO;
    MTLPixelFormat format=MTLPixelFormatInvalid;
    if (color) {
        base=slot<16 ? _targets[slot] : G3_SURFACE_GET(draw->address);
        if (slot==16 && base && !draw->index_address && draw->index_count==3 &&
            c[0x31e]==(draw->width|(draw->height<<16)) && !(c[0x1e0]&(1u<<30)) &&
            (!g3Matches(base,draw->width,draw->height))) base=nil;
        unsigned samples=hostSamples(draw->color_samples,_singleSample);
        if (_singleSample && slot==16 && [_twoSampleSurfaces containsObject:@(draw->address)]!=(draw->color_samples==2)) base=nil;
        id<MTLTexture> exposurePrior=incompleteExposure ? base : nil;
        if (incompleteExposure && base && (base.pixelFormat!=MTLPixelFormatRG16Float ||
            !g3Matches(base,draw->width,draw->height))) base=nil;
        if ((!base || base.sampleCount!=samples || !g3Contains(base,draw->width,draw->height)) && slot==16 && !(c[0x1e0]&(1u<<30))) base=[self surface:draw];
        if (!base || base.sampleCount!=samples || !g3Contains(base,draw->width,draw->height)) return g3DrawError(draw,__LINE__);
        format=incompleteExposure ? MTLPixelFormatRG16Float :
            draw->format==0x28828 ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatBGRA8Unorm_sRGB;
        exposureInitialized=incompleteExposure && base==exposurePrior;
        if (![self validColorSource:base address:draw->address]) {
            NSLog(@"Metal 4 rejected a stale primary color attachment");
            return g3DrawError(draw,__LINE__);
        }
        // Incomplete exposure binds the exact RG16F target, never a BGRA
        // reinterpretation. The usual BGRA layout pair cannot need an upgrade.
        if (incompleteExposure && base.pixelFormat!=format) return g3DrawError(draw,__LINE__);
        target=base.pixelFormat==format ? base : (_pass.base==base && _pass.format==format
            ? _pass.targetView : [self colorView:base address:draw->address format:format swizzle:NO]);
        if (!target) return g3DrawError(draw,__LINE__);
    }
    id<MTLTexture> second=nil;
    if (mask&0xf0) {
        uintptr_t address=(uintptr_t)c[0x327]<<8;
        if (_textureUsageMode!=G3TextureAdaptive)
            [self invalidateColorResolveAt:address];
        id<MTLTexture> other=G3_SURFACE_GET(address);
        if (!other || other.width!=target.width || other.height!=target.height || other.sampleCount!=target.sampleCount ||
            (c[0x32b]!=0x28828 && c[0x32b]!=0x28e28)) return g3DrawError(draw,__LINE__);
        MTLPixelFormat pf=c[0x32b]==0x28828 ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatBGRA8Unorm_sRGB;
        if (![self validColorSource:other address:address]) {
            NSLog(@"Metal 4 rejected a stale secondary color attachment");
            return g3DrawError(draw,__LINE__);
        }
        second=pf==other.pixelFormat ? other : (_pass.secondary==other && _pass.format2==pf
            ? _pass.secondView : [self colorView:other address:address format:pf swizzle:NO]);
        if (!second) return g3DrawError(draw,__LINE__);
    }
    id<MTLTexture> depth=nil;
    id<MTLDepthStencilState> depthState=nil;
    if (control&3) {
        const uintptr_t depthAddress=(uintptr_t)c[0x14]<<8;
        depth=G3_SURFACE_GET(depthAddress);
        // Keep the previous gate and order. On failure alone classify each
        // predicate and retain bounded attachment fields for copy/export.
        const BOOL depthTypeOK=depth && depth.pixelFormat==MTLPixelFormatDepth32Float_Stencil8;
        G3DepthOwnerState owner=G3DepthOwnerUnchecked;
        const BOOL depthOwnerOK=depthTypeOK && [_replay valid:@(depthAddress) depthOwner:&owner];
        if(depthOwnerOK) owner=G3DepthOwnerValid;
        if (!depthOwnerOK || !g3Contains(depth,draw->width,draw->height) ||
            (color && (depth.width!=target.width || depth.height!=target.height || depth.sampleCount!=target.sampleCount))) {
            // An alternate Z read base is a witness, not a fallback. Do
            // not bind it, refresh validity, or expose either guest address.
            const G3LiverpoolDepthReceipt receipt=g3_liverpool_depth_receipt(c);
            const id<MTLTexture> readSide=receipt.bases==G3DepthBasesSame ? depth :
                c[0x12] ? G3_SURFACE_GET((uintptr_t)c[0x12]<<8) : nil;
            G3DepthAttachmentInfo info={
                .depth={(unsigned)depth.width,(unsigned)depth.height,(unsigned)depth.sampleCount,(unsigned)depth.pixelFormat},
                .color={(unsigned)target.width,(unsigned)target.height,(unsigned)target.sampleCount,(unsigned)target.pixelFormat},
                .drawWidth=draw->width,.drawHeight=draw->height,.owner=owner,
                .readSide={(unsigned)readSide.width,(unsigned)readSide.height,(unsigned)readSide.sampleCount,(unsigned)readSide.pixelFormat},
                .bases=receipt.bases,.guestDepthSamples=receipt.guestSamples,.depthTests=receipt.testsDepth,.depthWrites=receipt.writesDepth};
            const G3DepthAttachmentRejection why=g3_depth_attachment_check(depth!=nil,depthTypeOK,depthOwnerOK,
                info.depth.width<info.drawWidth || info.depth.height<info.drawHeight,
                color && (info.depth.width!=info.color.width || info.depth.height!=info.color.height),
                color && info.depth.samples!=info.color.samples);
            g3_render_depth_attachment_failure(why,draw->vs,draw->ps,__LINE__,&info);
            g3RenderLog("gnm-indexed-depth-rejected reason=%s draw=%ux%u depth=%ux%u/%ux format=%u color=%ux%u/%ux format=%u owner=%s",
                g3_depth_attachment_reason(why),info.drawWidth,info.drawHeight,info.depth.width,info.depth.height,
                info.depth.samples,info.depth.format,info.color.width,info.color.height,info.color.samples,info.color.format,
                g3_depth_owner_reason(info.owner));
            g3RenderLog("gnm-indexed-depth-bases relation=%s z=%s guest-depth=%ux read-object=%ux%u/%ux format=%u",
                g3_depth_bases_text(info.bases),g3_depth_access_text(info.depthTests,info.depthWrites),info.guestDepthSamples,
                info.readSide.width,info.readSide.height,info.readSide.samples,info.readSide.format);
            return g3DrawError(draw,__LINE__);
        }
        uint32_t bits[]={control,stencil ? c[0x10b] : 0,stencil ? c[0x10c] : 0,stencil ? c[0x10d] : 0};
        // nxnative dss_get (0c679a9) with the exact GNM state words as key.
        depthState=(__bridge id)nvn_hm_get(&_depthStates,bits);
        if (!depthState) {
            MTLDepthStencilDescriptor *d=[MTLDepthStencilDescriptor new];
            d.depthCompareFunction=control&2 ? (control>>4)&7 : MTLCompareFunctionAlways;
            d.depthWriteEnabled=(control&6)==6;
            if (stencil) {
                d.frontFaceStencil=g3Stencil(c[0x10b],(control>>8)&7,c[0x10c]);
                d.backFaceStencil=control&128 ? g3Stencil(c[0x10b]>>12,(control>>20)&7,c[0x10d]) : d.frontFaceStencil;
                if (!d.frontFaceStencil || !d.backFaceStencil) return g3DrawError(draw,__LINE__);
            }
            depthState=[_device newDepthStencilStateWithDescriptor:d];
            if (!depthState) return g3DrawError(draw,__LINE__);
            if (_depthStates.n>=1024) nvn_hm_clear(&_depthStates,g3DropPipeline);
            nvn_hm_put(&_depthStates,bits,(__bridge_retained void *)depthState);
        }
    }
    if (!color && !depth) return g3DrawError(draw,__LINE__);
    NSUInteger samples=color ? target.sampleCount : depth.sampleCount;
    id<MTLTexture> secondary=second.parentTexture ?: second;
    BOOL feedback=color && (g3ReadsOutput(&fragment,draw->address) || g3ReadsOutput(&vertex,draw->address));
    // The specialized exposure path already requires a distinct producer.
    // Its G/R view cannot use the generic BGRA attachment-feedback copy.
    if (incompleteExposure && feedback) return g3DrawError(draw,__LINE__);
    if (_pendingDepth && !g3CanFoldDepth(_pendingDepth,depth,!target && !second,
        vertex.images || fragment.images,draw->width,draw->height) && ![self landClear:error])
        return g3DrawError(draw,__LINE__);

    BOOL stencilOnly=stencil && color && g3StencilOnly(control,c[0],c[3],_boundsSupported,_pendingDepth!=nil);
    if (_pass) {
        G3Reason reason=G3PassCount;
        if (_pass.base!=base || _pass.secondary!=secondary || _pass.depth!=depth ||
            _pass.format!=format || _pass.format2!=second.pixelFormat || _pass.stencil!=stencil ||
            _pass->stencilOnly!=stencilOnly) reason=G3Target;
        // The only fixed per-draw storage is the visibility query array.
        else if (_pass.visibility && _pass.draws>=_pass->visibilityCount) reason=G3Capacity;
        else if (!!draw->samples_passed!=!!_pass.visibility) reason=G3Query;
        else if (feedback || g3NeedsResolve(self,&vertex,_resolved,_twoSampleSurfaces) ||
                 g3NeedsResolve(self,&fragment,_resolved,_twoSampleSurfaces)) reason=G3Hazard;
        if (reason!=G3PassCount && ![self finishGeometry:reason error:error]) return g3DrawError(draw,__LINE__);
    }
    unsigned splits=0;
    // nxnative pass_split_try: only store and reopen a live pass when the
    // queue is idle and enough draws remain to cover the extra store/load.
    // The PM4 scanner cannot look through as-yet-unfetched indirect chunks.
    // Never introduce a new partial-output interval on a live VideoOut
    // slot until the independent flip queue has an exact producer ticket.
    if (slot==16 && _pass && !_pass->skipSplit && (!_pass.visibility || !_strictWaits) && !_pendingDepth) {
        unsigned n=[_replay splitThreshold:_pass.draws splits:_pass->splits];
        if (n) {
            G3Lookahead stop;
            if (!g3InspectPass(draw,MAX(n/4,16u),&stop)) {
                _pass->skipSplit=YES;
                if (_traceFetch) {
                    static unsigned skips[256]; // serial PM4 worker
                    if (!(skips[stop.op]++%120))
                        fprintf(stderr,"Metal 4 pass split skipped: %ux%u after %u draws, %u subsequent, stop=%02x reg=%03x remaining=%u\n",
                                draw->width,draw->height,_pass.draws,stop.draws,stop.op,stop.reg,draw->remaining);
                }
            }
            else {
                splits=_pass->splits+1;
                if (![self finishGeometry:G3LongPass error:error]) return g3DrawError(draw,__LINE__);
            }
        }
    }
#if G3_AIR_GLYPH_ROI
    unsigned glyphTag=0;
    if (slot==16 && color && mask==15 && !depth && !second && !feedback && !_pendingDepth &&
        !draw->samples_passed && draw->instances==1 && !draw->strip &&
        (!_pass || (!_pass.depth && !_pass.secondary && !_pass.visibility))) {
        glyphTag=airGlyphProbeTake(draw,target);
        if (glyphTag && _pass && ![self finishGeometry:G3LongPass error:error])
            return g3DrawError(draw,__LINE__);
    }
#endif
    G3Pass *batch=_pass;
    if (!batch) {
        batch=[G3Pass new];
        if (_useUniformSnapshots) g3UniformBegin(&_uniform);
        batch->splits=splits;
        batch.objects=[NSMutableArray array];
        batch.set=_replay.residency;
        batch.base=base;
        batch->videoSlot=slot;
        batch.secondary=secondary;
        batch->colorAddress=slot==16 ? draw->address : 0;
        batch->secondAddress=(uintptr_t)c[0x327]<<8;
        batch->depthAddress=(uintptr_t)c[0x14]<<8;
        batch.targetView=target;
        batch.secondView=second;
        batch.depth=depth;
        batch.format=format;
        batch.format2=second.pixelFormat;
        batch.stencil=stencil;
        batch->stencilOnly=stencilOnly;
    }
    NSMutableArray *objects=batch.objects;
    id<MTLResidencySet> set=batch.set;
    id<MTL4ArgumentTable> v=_replay.vertex;
    id<MTL4ArgumentTable> f=_replay.fragment;
    if (!v || !f || !set) return g3DrawError(draw,__LINE__);
    G3Range transform={0};
    if (adjusted) {
        float value[]={vp[0]<0 ? -1 : 1, vp[2]>0 ? -1 : 1, symmetric ? 0.5f : 1, symmetric ? 0.5f : 0};
        transform=batch->clipTransform;
        if (!transform.contents || memcmp(transform.contents,value,sizeof(value)))
        {
            transform=[self snapshot:0 bytes:sizeof(value)];
            if (!transform.contents) return g3DrawError(draw,__LINE__);
            memcpy(transform.contents,value,sizeof(value));
            batch->clipTransform=transform;
        }
    }
    NSUInteger length=(NSUInteger)draw->index_count*draw->index_size;
    BOOL frozen=NO;
    G3Range ib={0};
    if (draw->index_address) {
        ib=[_replay guestRange:draw->index_address bytes:length];
        if (!ib.contents) {
            // Same pre-existing stream fallback; never change when live
            // zero-copy index buffers are read by actual GPU execution.
            ib=[self snapshot:draw->index_address bytes:length];
            frozen=_ps4IndexMemo && length<=G3_INDEX_MEMO_BYTES;
        }
    }
    if (draw->index_address && !ib.contents) return g3DrawError(draw,__LINE__);
    G3DrawOffsets offsets=g3DrawOffsets(c[0x102],draw->shader+0x4c,vertex.vertexSGPR,vertex.instanceSGPR);
    uint32_t maxIndex;
    int hit=0;
    // Sample on the serial encoder, separately from the live submission clock.
    BOOL sampled=_ps4IndexStats && ib.contents && !(g3IndexCalls&31);
    uint64_t start=sampled ? clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) : 0;
    NSUInteger slotHash=(draw->index_address>>3)^(draw->index_address>>10)^draw->index_count;
    BOOL bounded=frozen ? g3IndexMemoBound(&g3IndexMemos[slotHash&15],ib.contents,draw->index_size,
        draw->index_count,offsets.vertex,&maxIndex,&hit) :
        g3LastVertex(ib.contents,draw->index_size,draw->index_count,offsets.vertex,&maxIndex);
    if (_ps4IndexStats && ib.contents) {
        if (sampled) g3IndexCPU+=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)-start;
        g3IndexHits+=hit;
        if (!hit) g3IndexScanned+=draw->index_count;
        if (++g3IndexCalls==4096) {
            fprintf(stderr,"g3-index-bounds indexed=4096 hits=%llu scanned_indices=%llu samples=128 sampled_bound_cpu_ns=%llu\n",
                    (unsigned long long)g3IndexHits,(unsigned long long)g3IndexScanned,(unsigned long long)g3IndexCPU);
            g3IndexCalls=g3IndexHits=g3IndexScanned=g3IndexCPU=0;
        }
    }
    if (!bounded) return g3DrawError(draw,__LINE__);
    unsigned fragmentVariant=0;
#ifdef G3_IOS_FIRST_BATTLE
    if (!livePS && g3D2Eligible(_testOpeningD2,draw->vs,draw->ps,draw->width,draw->height,
                     (unsigned)samples,draw->format,control,mask) && !second && depth &&
        depth.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 && fs->recipe[2] &&
        [fs->name[2] isEqualToString:@"g3_3ea8243dc299f63d_2"]) {
        G3Stage captured={0};
        if (g3Layout(fs->recipe[2],draw->ps,draw->shader+0xc,&captured,NULL,NULL) &&
            !captured.incompatible && captured.images>=5 && captured.samplers>=4) {
            BOOL all2D=YES;
            for (unsigned image=0;all2D && image<5;image++) {
                const uint32_t *t=captured.descriptors+captured.imageAt[image];
                unsigned type=t[3]>>28;
                // Reject array / cube / volume declarations before material
                // lookup. A depth texture may resolve to a readable 2D plane.
                if (!g3D2PlainGuestTexture(type,t[4]&8191)) { all2D=NO; break; }
                id<MTLTexture> texture=[self material:t];
                all2D=texture && texture.textureType==MTLTextureType2D && texture.sampleCount==1;
            }
            if (all2D) {
                fragmentVariant=2;
                fragment=captured;
            }
        }
    }
#endif
    G3PipelineKey key={.vs=draw->vs,.ps=draw->ps,.variant=variantIndex|(fragmentVariant<<8),.clip=adjusted,
                      .format=(uint32_t)format,.second=(uint32_t)second.pixelFormat,.samples=(uint32_t)samples,
                      .blend=c[0x1e0],.blend2=c[0x1e1],.mask=mask};
    uint64_t streamAddress[12];
#if G3_AIR_GLYPH_ROI
    // Only the six sequential records actually used by the original draw.
    // No vertex positions inferred from descriptors, raw guest addresses
    // or uninterpreted payloads printed.
    airGlyphXYValid=false;
    airGlyphVisibleTag=0;
    airGlyphUVValid=false;
    airGlyphBoundAtlas=nil;
    const unsigned glyphStreamPair=g3AirUiGlyphPair(draw);
    const unsigned glyphFrame=atomic_load(&airUiTraceFrame);
    static unsigned glyphStreamAnchor,glyphStreamCounts[3];
    if(glyphFrame!=glyphStreamAnchor) {
        glyphStreamAnchor=glyphFrame;
        memset(glyphStreamCounts,0,sizeof(glyphStreamCounts));
    }
    const unsigned glyphStreamOccurrence=glyphStreamPair && glyphFrame && atomic_load(&airUiTraceBudget) &&
        !ib.contents && draw->instances==1 && maxIndex>=5 && offsets.vertex==maxIndex-5 ?
        ++glyphStreamCounts[glyphStreamPair-1] : 0;
#endif
    G3TextureDrawProbe storage={0};
    G3TextureDrawProbe *probe=_textureUsageTrace && g3TextureProbeWindow() &&
        target.width==1280 && target.height==720 && samples==2 && depth ? &storage : NULL;
    if (probe) {
        const uint32_t parameters[]={draw->index_count,draw->index_size,draw->instances,draw->strip,
            offsets.vertex,offsets.instance,control,c[0x10b],c[0x10c],c[0x10d],c[0x31e]};
        g3TextureProbeBytes(probe,parameters,sizeof(parameters));
        g3TextureProbeBytes(probe,vp,sizeof(vp));
        if (ib.contents) g3TextureProbeBytes(probe,ib.contents,length);
    }
    for (unsigned i=0;i<vertex.attributeCount;i++) {
        const uint32_t *a=vertex.attributes[i];
        uintptr_t address=g3Address(a);
        unsigned stride=(a[1]>>16)&0x3fff;
        MTLVertexFormat type=g3VertexFormat(a[3]);
        if (!address && !stride && !a[2] && !a[3]) {
            // Null GCN vertex descriptors return zero.
            type=MTLVertexFormatFloat4;
            stride=16;
        } else if (!address || !stride || stride>2048 || a[2]<=maxIndex || !type || (a[1]>>31)) {
            NSLog(@"Unsupported attribute %u (%x,%x,%x,%x)",i,a[0],a[1],a[2],a[3]);
            return g3DrawError(draw,__LINE__);
        }
        G3Range data=[self stream:address bytes:(maxIndex+1)*stride];
        if (!data.contents) return g3DrawError(draw,__LINE__);
#if G3_PLAY_ASPECT
        if (!ib.contents && draw->index_count==3 && maxIndex==2 && i==1 &&
            type==MTLVertexFormatFloat2 && base && fragment.images) {
            G3PlayExtent logical=g3LogicalSize(base);
            G3PlayExtent size={(unsigned)base.width,(unsigned)base.height};
            if (!g3SameSize(logical,size) && g3PixelTriangle(data.contents,stride,logical)) {
                // The shared vertex stream can outlive a resize. Only change
                // the private copy bound to this encoder.
                G3Range scaled=[self snapshot:0 bytes:stride*3];
                if (!scaled.contents) return g3DrawError(draw,__LINE__);
                const float w=size.width,h=size.height;
                const float uv[][2]={{0,-h},{2*w,h},{0,h}};
                for (unsigned k=0;k<3;++k)
                    memcpy((uint8_t *)scaled.contents+k*stride,uv[k],sizeof(uv[k]));
                data=scaled;
            }
        }
#endif
        streamAddress[i]=data.gpuAddress;
#if G3_AIR_GLYPH_ROI
        if (glyphStreamOccurrence && glyphStreamOccurrence<=3) {
            const unsigned components=type==MTLVertexFormatFloat ? 1 : type==MTLVertexFormatFloat2 ? 2 :
                                      type==MTLVertexFormatFloat3 ? 3 : type==MTLVertexFormatFloat4 ? 4 : 0;
            const uint64_t generation=runtime_memory_metal_generation();
            const NSUInteger first=(NSUInteger)offsets.vertex*stride;
            const NSUInteger span=5*stride+components*sizeof(float);
            if (components && !(generation&1) && components*sizeof(float)<=stride &&
                first<=data.length && span<=data.length-first) {
                float lo[4]={INFINITY,INFINITY,INFINITY,INFINITY},hi[4]={-INFINITY,-INFINITY,-INFINITY,-INFINITY};
                BOOL finite=YES;
                for(unsigned vtx=0;vtx<6;++vtx) {
                    float values[4];
                    memcpy(values,(const uint8_t *)data.contents+first+vtx*stride,components*sizeof(float));
                    for(unsigned c=0;c<components;++c) {
                        if (!isfinite(values[c])) finite=NO;
                        lo[c]=fminf(lo[c],values[c]);hi[c]=fmaxf(hi[c],values[c]);
                    }
                }
                if(finite && runtime_memory_metal_generation()==generation) {
                    fprintf(stderr,"AIR_NATIVE_GLYPH_STREAM anchor=%u pair=%u occurrence=%u "
                            "attr=%u metal_fmt=%lu stride=%u components=%u",
                            glyphFrame,glyphStreamPair,glyphStreamOccurrence,i,(unsigned long)type,stride,components);
                    for(unsigned c=0;c<components;++c) fprintf(stderr," %.6g:%.6g",lo[c],hi[c]);
                    if(glyphStreamPair==1 && i==0 && type==MTLVertexFormatFloat2) {
                        for(unsigned j=0;j<6;++j) memcpy(airGlyphXY[j],
                            (const uint8_t *)data.contents+first+j*stride,sizeof(airGlyphXY[j]));
                        airGlyphXYValid=runtime_memory_metal_generation()==generation;
                    }
                    if (glyphStreamPair==1 && i==3 && type==MTLVertexFormatFloat2) {
                        airGlyphUV[0]=lo[0];airGlyphUV[1]=lo[1];airGlyphUV[2]=hi[0];airGlyphUV[3]=hi[1];
                        airGlyphUVValid=true;
                    }
                    fputc('\n',stderr);
                }
            } else fprintf(stderr,"AIR_NATIVE_GLYPH_STREAM anchor=%u pair=%u occurrence=%u "
                           "attr=%u metal_fmt=%lu stride=%u components=unobserved\n",
                    glyphFrame,glyphStreamPair,glyphStreamOccurrence,i,(unsigned long)type,stride);
        }
#endif
        if (probe) g3TextureProbeBytes(probe,data.contents,data.length);
        key.type[i]=(uint32_t)type;
        key.stride[i]=stride;
    }
    // A shape mismatch is detected during binding, before encoding any
    // primitives. Retry the fragment stage once with the live descriptors.
retryPipeline:
    key.liveVS=vsToken;
    key.livePS=psToken;
    key.variant=variantIndex|(fragmentVariant<<8);
    if (probe) probe->key=nvn_hm_hash(&key,sizeof(key));
    id<MTLRenderPipelineState> pipeline=(__bridge id)g3PsoResidentGet(&_drawPipelines,&key);
    int vertexLayout=G3AuxInvalid,fragmentLayout=G3AuxInvalid;
    if (pipeline) G3_PHASE_COUNT(GPPsoLocalHit,1);
    if (!pipeline) {
        MTLVertexDescriptor *desc=[MTLVertexDescriptor new];
        for (unsigned i=0;i<vertex.attributeCount;i++) {
            desc.attributes[i].format=key.type[i];
            desc.attributes[i].bufferIndex=g3VertexSlot(i);
            desc.layouts[g3VertexSlot(i)].stride=key.stride[i];
        }
        MTL4RenderPipelineDescriptor *state=[MTL4RenderPipelineDescriptor new];
        NSString *const liveVertexEntry=vsLiveSlot ? vsLiveSlot->psoEntry : nil;
        NSString *const liveFragmentEntry=psLiveSlot ? psLiveSlot->psoEntry : nil;
        NSString *raw=liveVS ? nil : vs->name[variantIndex];
        NSString *ps=livePS ? (liveFragmentEntry ?: @"g3_live") : fs->name[fragmentVariant];
        // supplement.py emits aliases exclusively for an exact guest export.
        // A same-named supplement must never shadow the alias destination.
        NSString *clip=liveVS ? nil : vs->clip[variantIndex];
        NSString *vsAlias=liveVS || clip ? nil : _variants[raw];
        NSString *psAlias=livePS || fragmentVariant ? nil : _variants[ps];
        NSString *vertexProgram=liveVS ? (liveVertexEntry ?: @"g3_live") : (clip ?: vsAlias ?: raw);
        id<MTLLibrary> vsBank=liveVS ?: (!vsAlias && [_supplementNames containsObject:vertexProgram] ? _supplement : _guest);
        id<MTLLibrary> psBank=livePS ?: (!psAlias && !fragmentVariant && [_supplementNames containsObject:ps] ? _supplement : _guest);
        state.vertexFunctionDescriptor=function(vsBank,vertexProgram);
        state.fragmentFunctionDescriptor=function(psBank,psAlias ?: ps);
        if (fragmentVariant) g3RenderLog("gnm-indexed-fragment-variant shader=%016llx variant=%u profile=compact-d2",
                                           draw->ps,fragmentVariant);
        state.vertexDescriptor=desc;
        state.inputPrimitiveTopology=MTLPrimitiveTopologyClassTriangle;
        state.rasterSampleCount=samples;
        state.colorAttachments[0].pixelFormat=format;
        if (color && !g3Blend(state.colorAttachments[0],c[0x1e0],c[0x8e]&c[0x8f])) return g3DrawError(draw,__LINE__);
        if (second) {
            state.colorAttachments[1].pixelFormat=second.pixelFormat;
            if (!g3Blend(state.colorAttachments[1],c[0x1e1],mask>>4)) return g3DrawError(draw,__LINE__);
        }
        MTL4PipelineOptions *options=[MTL4PipelineOptions new];
        options.shaderReflection=MTL4ShaderReflectionBindingInfo |
            ((liveVS || livePS) ? MTL4ShaderReflectionBufferTypeInfo : 0);
        state.options=options;
        NSString *name=[NSString stringWithFormat:@"indexed/%@/%@",vertexProgram,ps];
#if G3_NX_AGGREGATES
        uint64_t lookupStart=g3NxNow();
#endif
        // Untagged and immutable prebake fallbacks keep their old direct
        // path. A runtime variant enters the shared archive only when its
        // actual bound library was registered from an exact scoped record.
        BOOL direct=(liveVS && !liveVertexEntry) || (livePS && !liveFragmentEntry);
        pipeline=direct ? [_pipelineCache compileDirectRenderDescriptor:state error:error] :
                          [_pipelineCache pipelineForKey:name descriptor:state error:error];
#if G3_NX_AGGREGATES
        g3NxAdd(NxSubmitPsoNs,g3NxNow()-lookupStart);
#endif
        if (!pipeline) {
            g3_render_indexed_resource_failure(false,draw->vs,draw->ps,key.variant,__LINE__,3,0,-1,-1);
            return g3DrawError(draw,__LINE__);
        }

        // Static catalogs are keyed by the final entry point, including
        // guest aliases and clip variants. Live libraries share entry names.
        vertexLayout=liveVS ? g3LiveAuxLayout(pipeline.reflection.vertexBindings,@"vertex",vertexProgram)
                            : g3AuxLayout(_auxLayouts,vsBank==_supplement,@"vertex",vertexProgram);
        fragmentLayout=livePS ? g3LiveAuxLayout(pipeline.reflection.fragmentBindings,@"fragment",ps)
                              : g3AuxLayout(_auxLayouts,psBank==_supplement,@"fragment",psAlias ?: ps);
        if (vertexLayout==G3AuxInvalid || fragmentLayout==G3AuxInvalid) {
            BOOL frag=vertexLayout!=G3AuxInvalid;
            g3_render_shader_failure(frag,frag ? draw->ps : draw->vs,"layout-rejected","aux-layout-mismatch");
            return g3DrawError(draw,__LINE__);
        }
        void *owner=(__bridge_retained void *)pipeline;
        if (g3PsoResidentPut(&_drawPipelines,&key,owner,g3DropPipeline,g3DrawPsoUnindex,
                            (__bridge void *)_drawLiveKeys))
            g3DrawPsoIndexKey(_drawLiveKeys,&key);
        else g3DropPipeline(owner);
    }
    if (!_bindingPlans) _bindingPlans=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsWeakMemory|NSPointerFunctionsObjectPointerPersonality
                                                           valueOptions:NSPointerFunctionsStrongMemory];
    NSArray *plans=[_bindingPlans objectForKey:pipeline];
    if (!plans) {
        NSArray *vp=g3BindingStagePlan(pipeline.reflection.vertexBindings,vertexLayout);
        NSArray *fp=g3BindingStagePlan(pipeline.reflection.fragmentBindings,fragmentLayout);
        if (!vp || !fp) {
            const bool frag=vp!=nil;
            g3_render_shader_failure(frag,frag ? draw->ps : draw->vs,"layout-rejected","reflection-layout-rejected");
            g3_render_indexed_resource_failure(frag,draw->vs,draw->ps,frag ? fragmentVariant : variantIndex,__LINE__,4,0,-1,-1);
            return g3DrawError(draw,__LINE__);
        }
        plans=@[vp,fp];
        [_bindingPlans setObject:plans forKey:pipeline];
    }
    if (incompleteExposure && !g3IncompleteVertexReadOnly(pipeline.reflection)) {
        g3_render_shader_failure(false,draw->vs,"layout-rejected","incomplete-list-vertex-access");
        return g3DrawError(draw,__LINE__);
    }
    g3PrepareDraw(!batch.encoder,v,f,pipeline);
    if (adjusted) enc_r_args(nil,MTLRenderStageVertex,transform.gpuAddress,28);
    for (unsigned i=0;i<vertex.attributeCount;i++) enc_r_vbuf_vb(nil,g3VertexSlot(i),streamAddress[i]);
#if G3_AIR_NATIVE_UI_BINDINGS
    airUiBindingKind=g3AirUiBindingBegin(draw);
#if G3_AIR_GLYPH_ROI
    airGlyphMatrixArm=airUiBindingKind && !liveVS && adjusted && variantIndex==0 ? airUiBindingKind : 0;
    if (airUiBindingKind) {
        if (airGlyphMatrixArm && transform.contents && transform.length>=4*sizeof(float)) {
            float clip[4];memcpy(clip,transform.contents,sizeof(clip));
            memcpy(airGlyphClip,clip,sizeof(clip));
            airGlyphVP[0]=vp[1]-fabs(vp[0]);airGlyphVP[1]=vp[3]-fabs(vp[2]);
            airGlyphVP[2]=2*fabs(vp[0]);airGlyphVP[3]=2*fabs(vp[2]);
            fprintf(stderr,"AIR_NATIVE_GLYPH_VIEW pair=%u occurrence=%u "
                    "actual=%.6g,%.6g,%.6g,%.6g depth=%.6g,%.6g clip=%.6g,%.6g,%.6g,%.6g\n",
                    airUiBindingKind,airUiBindingCount[airUiBindingKind-1],
                    vp[1]-fabs(vp[0]),vp[3]-fabs(vp[2]),2*fabs(vp[0]),2*fabs(vp[2]),
                    vp[5]-(symmetric ? vp[4] : 0),vp[5]+vp[4],clip[0],clip[1],clip[2],clip[3]);
        } else airGlyphMatrixArm=0;
        fprintf(stderr,"AIR_NATIVE_GLYPH_GUARD pair=%u occurrence=%u admitted=%u slot=%u mask=%#x "
            "db=%#x depth=%u second=%u feedback=%u pending_depth=%u query=%u instances=%u strip=%u "
            "previous_depth=%u previous_second=%u previous_query=%u metal_fmt=%lu samples=%lu "
            "vertex_attrs=%u fetch_modes=%u,%u\n",
            airUiBindingKind,airUiBindingCount[airUiBindingKind-1],glyphTag,slot,mask,control,
            depth!=nil,second!=nil,feedback,_pendingDepth!=nil,draw->samples_passed!=0,draw->instances,draw->strip,
            _pass.depth!=nil,_pass.secondary!=nil,_pass.visibility!=nil,
            (unsigned long)target.pixelFormat,(unsigned long)target.sampleCount,vertex.attributeCount,
            (unsigned)vertex.vertexSGPR,(unsigned)vertex.instanceSGPR);
        for(unsigned j=0;j<MIN(vertex.attributeCount,8u);++j) {
            const uint32_t *a=vertex.attributes[j];
            fprintf(stderr,"AIR_NATIVE_GLYPH_VERTEX_LAYOUT pair=%u occurrence=%u binding=%u selector=%#x\n",
                airUiBindingKind,airUiBindingCount[airUiBindingKind-1],j,a[3]&4095);
        }
    }
#endif
    if (airUiBindingKind)
        fprintf(stderr,"AIR_UI_PSO pair=%u occurrence=%u target=%lux%lu alpha_state=%#x mask=%#x variant=%u,%u "
            "clip=%u vp=%.3f,%.3f,%.3f,%.3f\n",airUiBindingKind,airUiBindingCount[airUiBindingKind-1],
            (unsigned long)target.width,(unsigned long)target.height,c[0x1e0],mask,variantIndex,fragmentVariant,
            (unsigned)adjusted,vp[0],vp[1],vp[2],vp[3]);
#endif
    BOOL vertexBound=[self bindStage:&vertex plan:plans[0] table:v objects:objects set:set output:(base ?: depth) cached:&batch->auxiliary[0]
        probe:probe
    ];
#if G3_AIR_GLYPH_ROI
    airGlyphMatrixArm=0;
#endif
#if G3_AIR_GLYPH_PS_ABI
    airTitleAuxRoute=0;
    if (!livePS && !fragmentVariant && draw->width==1680 && draw->height==720 && slot==16 &&
        control==0x700732 && mask==15 && draw->index_count==6 && draw->instances==1 &&
        !draw->samples_passed && !draw->strip && !feedback && !second && target.sampleCount==1 &&
        target.pixelFormat==MTLPixelFormatBGRA8Unorm && c[0x1e0]==0x61000504) {
        NSString *alias=_variants[fs->name[0]];
        airTitleAuxRoute=g3AirTitlePSRoute(draw->ps,alias.UTF8String);
    }
#endif
    BOOL fragmentBound=vertexBound && [self bindStage:&fragment plan:plans[1] table:f objects:objects set:set output:(base ?: depth) cached:&batch->auxiliary[1]
        probe:probe
    ];
#if G3_AIR_GLYPH_PS_ABI
    airTitleAuxRoute=0;
#endif
#if G3_AIR_NATIVE_UI_BINDINGS
    airUiBindingKind=0;
#endif
    if (!fragmentBound) {
#ifdef GOW3_IOS_PLAY
        if (vertexBound && fragment.textureMismatch && !livePS) {
            livePS=[self liveStage:&fragment vertex:NO draw:draw token:&psToken liveSlot:&psLiveSlot error:error];
            if (livePS) {
                fs->checkLiveFragment=YES;
                fragmentVariant=0;
                goto retryPipeline;
            }
        }
#endif
        uint64_t program=vertexBound ? draw->ps : draw->vs;
        unsigned activeVariant=vertexBound ? fragmentVariant : variantIndex;
        g3RenderLog("gnm-indexed-bind-error stage=%s shader=%016llx variant=%u",
                      vertexBound ? "fragment" : "vertex",program,activeVariant);
        g3_render_shader_failure(vertexBound,program,"layout-rejected",NULL);
        g3_render_indexed_resource_failure(vertexBound,draw->vs,draw->ps,activeVariant,
            g3IndexedDiagnostic.line,g3IndexedDiagnostic.op,g3IndexedDiagnostic.index,
            g3IndexedDiagnostic.expected,g3IndexedDiagnostic.actual);
        return g3DrawError(draw,__LINE__);
    }
    // g3PrepareDraw invalidates both shadows for every new encoder.
    // Keep every changed binding alive even if the lookup maps are flushed.
    if (pipeline!=g_enc_pso) [objects addObject:pipeline];
    if (depthState && depthState!=g_enc_dss) [objects addObject:depthState];
    if (!batch.encoder) {
        [objects addObject:v];
        [objects addObject:f];
        id<MTL4CommandBuffer> commands=_replay.commands;
        if (!commands) return g3DrawError(draw,__LINE__);
        if (base) {
            [objects addObjectsFromArray:@[base,target]];
            [set addAllocation:base];
        }
        MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
        if (draw->samples_passed) {
            id<MTLBuffer> visibility=[_replay visibilityBufferFrom:&batch->visibilityStart];
            if (!visibility || visibility.length/8<=batch->visibilityStart) return g3DrawError(draw,__LINE__);
            batch.visibility=visibility;
            batch->visibilityCount=(unsigned)(visibility.length/8)-batch->visibilityStart;
            pass.visibilityResultBuffer=visibility;
        }
#if G3_AIR_GLYPH_ROI
        // Never share Metal visibility storage with guest queries. This
        // augments an existing pass and resets only the isolated host buffer.
        if (!pass.visibilityResultBuffer && !second &&
            airGlyphVisibilityTake(target,depth,slot)) {
            id<MTLBuffer> witness=[_device newBufferWithLength:256 options:MTLResourceStorageModeShared];
            if (witness) {
                memset(witness.contents,0,256);
                [set addAllocation:witness];
                [objects addObject:witness];
                batch.airGlyphVisibility=witness;
                batch->airGlyphVisibilityAnchor=atomic_load(&airUiTraceFrame);
                batch->airGlyphVisibilityWidth=(unsigned)target.width;
                pass.visibilityResultBuffer=witness;
                pass.visibilityResultType=MTLVisibilityResultTypeReset;
                // Before the existing render encoder, no change to its loads.
                id<MTLBuffer> rgba=[_device newBufferWithLength:G3GlyphWitnessBytes options:MTLResourceStorageModeShared];
                if (rgba) {
                    [set addAllocation:rgba]; [objects addObject:rgba];
                    if (airGlyphWitnessCopy(_replay,target,rgba,airGlyphColorRegion(target.width),0)) {
                        batch.airGlyphColorWitness=rgba;
                        batch.airGlyphAtlases=[NSMutableArray arrayWithCapacity:3];
                    }
                }
            }
        }
#endif
        pass.colorAttachments[0].texture=target;
        pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
        if (_commonColorLoad && color && slot<16)
            g3CommonColorLoad(pass.colorAttachments[0],(atomic_load(&_initializedVideoColor)&(1u<<slot))!=0);
        else if (incompleteExposure)
            g3CommonColorLoad(pass.colorAttachments[0],exposureInitialized);
        pass.colorAttachments[0].storeAction=MTLStoreActionStore;
        if (second) {
            [objects addObject:second];
            [set addAllocation:second.parentTexture ?: second];
            pass.colorAttachments[1].texture=second;
            pass.colorAttachments[1].loadAction=MTLLoadActionLoad;
            pass.colorAttachments[1].storeAction=MTLStoreActionStore;
        }
        if (depth) {
            [objects addObject:depth];
            [set addAllocation:depth];
            batch->cleared=!!_pendingDepth;
            g3LoadPlanes(pass,depth,!stencilOnly,stencil || batch->cleared,batch->cleared ? _clear : (G3Clear){0});
            // sd_finish chooses the final store only when the pass ends.
            if (!stencilOnly) pass.depthAttachment.storeAction=MTLStoreActionUnknown;
            if (stencil || batch->cleared) pass.stencilAttachment.storeAction=MTLStoreActionUnknown;
            if (batch->cleared) {
                [_replay foldedClear];
                _pendingDepth=nil;
            }
        }
#if G3_AIR_NATIVE_HORPLUS_SPOTS
        BOOL unusedInput=NO;
        batch.airUpSamples=airHorUpStart(_replay,_device,target,batch->colorAddress,nil,
                                         &batch->airUpSerial,&unusedInput,YES);
        batch->airUpFirstVS=draw->vs; batch->airUpFirstPS=draw->ps;
        batch->airUpLoad=(unsigned)pass.colorAttachments[0].loadAction;
#endif
#if G3_AIR_GLYPH_ROI
        // Enclose an already-existing renderer pass without changing its
        // attachments, depth test, boundaries, query or next draw.
        const unsigned naturalTag=(!glyphTag && !second && !draw->samples_passed) ?
            airGlyphNaturalTake(target,depth,slot,control,pass.colorAttachments[0].loadAction,
                               pass.colorAttachments[0].storeAction) : 0;
        if (naturalTag) {
            id<MTLBuffer> roi=[_device newBufferWithLength:2*AirGlyphBytes options:MTLResourceStorageModeShared];
            if (roi) {
                [set addAllocation:roi];
                [objects addObject:roi];
                if (airGlyphCopy(_replay,target,roi,0)) {
                    batch.airGlyphNaturalPass=roi;
                    batch->airGlyphTag=naturalTag;
                }
            }
        }
        if(glyphTag && pass.colorAttachments[0].loadAction==MTLLoadActionLoad &&
           pass.colorAttachments[0].storeAction==MTLStoreActionStore) {
            id<MTLBuffer> roi=[_device newBufferWithLength:2*AirGlyphBytes options:MTLResourceStorageModeShared];
            if(!roi) fprintf(stderr,"AIR_NATIVE_GLYPH_COPY tag=%u stage=allocate result=0\n",glyphTag);
            if(roi) {
                [set addAllocation:roi];
                [objects addObject:roi];
                if(airGlyphCopy(_replay,target,roi,0)) {
                    batch.airGlyphSnapshot=roi;
                    batch->airGlyphTag=glyphTag;
                }
                fprintf(stderr,"AIR_NATIVE_GLYPH_COPY tag=%u stage=before result=%u\n",
                        glyphTag,batch.airGlyphSnapshot!=nil);
            }
        } else if(glyphTag) {
            fprintf(stderr,"AIR_NATIVE_GLYPH_COPY tag=%u stage=load-store result=0 load=%lu store=%lu\n",
                glyphTag,(unsigned long)pass.colorAttachments[0].loadAction,(unsigned long)pass.colorAttachments[0].storeAction);
        }
#endif
        id<MTL4RenderCommandEncoder> encoder=[commands renderCommandEncoderWithDescriptor:pass];
        if (!encoder) return g3DrawError(draw,__LINE__);
        orderedRender(encoder);
        g3ProfileStart(encoder,'R',pass);
        g3ProfileProgram(encoder,"first-ps",draw->ps,draw->width,draw->height,1);
        [encoder setArgumentTable:v atStages:MTLRenderStageVertex];
        [encoder setArgumentTable:f atStages:MTLRenderStageFragment];
        batch.commands=commands;
        batch.encoder=encoder;
        _pass=batch;
    }
    id<MTL4RenderCommandEncoder> encoder=batch.encoder;
#if G3_INTERNAL_RASTER_METRICS
    id<MTLTexture> raster=base ?: depth;
    G3PlayExtent logical=g3LogicalSize(raster);
    float actualVP[4]={vp[0],vp[1],vp[2],vp[3]};
    unsigned sx=c[0xc]&0x7fff,sy=(c[0xc]>>16)&0x7fff;
    if (logical.width && logical.height) {
        actualVP[0]*=(float)raster.width/logical.width;
        actualVP[2]*=(float)raster.height/logical.height;
        sx=g3SceneEdge(sx,logical.width,(unsigned)raster.width);
        sy=g3SceneEdge(sy,logical.height,(unsigned)raster.height);
    }
    g3RasterMetrics("indexed",target,depth,slot,draw->width,draw->height,actualVP,sx,sy);
#endif
    if (!g3ApplyDraw(encoder,pipeline,depthState,draw,vp,symmetric,base ?: depth)) {
        g3RenderLog("gnm-unsupported-stencil-reference control=%x ops=%x front=%x back=%x",
                    c[0x200],c[0x10b],c[0x10c],c[0x10d]);
        return g3DrawError(draw,__LINE__);
    }
    if (draw->samples_passed) {
        enc_r_visibility(encoder,MTLVisibilityResultModeCounting,(batch->visibilityStart+batch.draws)*8);
    }
    MTLPrimitiveType primitive=draw->strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
#if G3_AIR_NATIVE_UI_TRACE
    if (g3AirUiTraceDraw(draw,"geometry_encoded",slot,target,nil,vp,
                         (vertex.flat?1u:0u)|(fragment.flat?2u:0u)|(ib.contents?4u:0u))) {
#if G3_AIR_NATIVE_HORPLUS_SPOTS
        airHorLineageDraw(_replay,draw,"geometry",target,nil,UINT_MAX);
#endif
    }
#endif
#if G3_AIR_GLYPH_ROI
    const bool glyphVisibility=airGlyphVisibleTag && batch.airGlyphVisibility && !draw->samples_passed &&
        !batch.visibility && !feedback && !second && control==0x700732 && batch->airGlyphVisibilityCount<3 &&
        batch->airGlyphVisibilityAnchor==atomic_load(&airUiTraceFrame);
    if (glyphVisibility) {
        unsigned k=batch->airGlyphVisibilityCount++;
        batch->airGlyphVisibilityTag[k]=airGlyphVisibleTag;
        if(batch.airGlyphColorWitness && airGlyphBoundAtlas && airGlyphUVValid &&
            batch.airGlyphAtlases.count==k) {
            [batch.airGlyphAtlases addObject:airGlyphBoundAtlas];
            memcpy(batch->airGlyphAtlasUV[k],airGlyphUV,sizeof(airGlyphUV));
        }
        enc_r_visibility(encoder,MTLVisibilityResultModeCounting,k*sizeof(uint64_t));
    }
#endif
    if (ib.contents) [encoder drawIndexedPrimitives:primitive indexCount:draw->index_count
            indexType:draw->index_size==2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
            indexBuffer:ib.gpuAddress indexBufferLength:length instanceCount:draw->instances
            baseVertex:(int32_t)offsets.vertex baseInstance:offsets.instance];
    else [encoder drawPrimitives:primitive vertexStart:offsets.vertex vertexCount:draw->index_count
                    instanceCount:draw->instances baseInstance:offsets.instance];
#if G3_AIR_GLYPH_ROI
    if (glyphVisibility) enc_r_visibility(encoder,MTLVisibilityResultModeDisabled,0);
#endif
#if TARGET_OS_OSX
    if (incompleteExposure && _traceFetch) {
        static unsigned printed;
        if (printed<24) {
            ++printed;
            fprintf(stderr,"G3 encoded RG16F TriangleList vertices=%u instances=%u extent=%ux%u load=%u\n",
                    draw->index_count,draw->instances,draw->width,draw->height,(unsigned)exposureInitialized);
        }
    }
#endif
    if (probe) g3TextureProbeDraw(encoder,*probe,draw->ps);
    if (!livePS && _textureUsageTrace && batch.draws>=120 && draw->ps==0x3ea8243dc299f63dULL &&
        target.width==1280 && target.height==720 && samples==2 && depth &&
        target.pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB &&
        [(_variants[fs->name[0]] ?: fs->name[0]) isEqualToString:@"g3_3ea8243dc299f63d_2"])
        g3TextureProbeArm();
#ifdef G3_IOS_FIRST_BATTLE
    if (fragmentVariant==2) [_replay markBattleCalibrationDraw:YES];
#endif
    batch.draws++;
#if G3_AIR_GLYPH_ROI
    if (batch.airGlyphNaturalPass) {
        const unsigned pair=g3AirUiGlyphPair(draw);
        if (pair) ++batch->airGlyphCandidates[pair-1];
    }
    if (batch.airGlyphSnapshot && ![self finishGeometry:G3LongPass error:error])
        return g3DrawError(draw,__LINE__);
#endif
    if (feedback && ![self finishGeometry:G3Hazard error:error]) return g3DrawError(draw,__LINE__);
#ifdef GOW3_IOS_PLAY
    G3LiveLibrarySlot *used[]={vsLiveSlot,psLiveSlot};
    for (unsigned i=0;i<2;i++) if (used[i] && used[i]->psoRecord && !used[i]->psoRecordAccepted) {
        used[i]->psoRecordAccepted=YES;
        [_pipelineCache rememberAcceptedLiveVariant:used[i]->psoRecord];
        if (getenv("G3_LIVE_PSO_TRACE"))
            g3RenderLog("live-variant-draw stage=%s program=%016llx entry=%s restored=%u archive_hit=%u pso=%s",
                        i ? "ps" : "vs",i ? draw->ps : draw->vs,used[i]->psoEntry.UTF8String,
                        used[i]->psoRestored,[_pipelineCache liveArchiveProducedPipeline:pipeline],
                        ([_pipelineCache exactLivePipelineKey:pipeline] ?: @"direct").UTF8String);
    }
#endif
    if (color && slot<16) {
        if (_commonColorLoad) atomic_fetch_or(&_initializedVideoColor,1u<<slot);
        _texturedSlots|=1u<<slot;
#if G3_TRACK_GUEST_EOP
        if (g3EopTraceEnabled) g3MarkObservedSlot(slot,g3WorkerIngressJob(),&_renderedSlots);
        else
#endif
        _renderedSlots|=1u<<slot;
    }
    return YES;
}

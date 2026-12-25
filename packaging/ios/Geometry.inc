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
    stage->nativePS=recipe.length>=16 && !memcmp(p,"G3P2",4);
    if (stage->nativePS || (recipe.length>=16 && !memcmp(p,"G3L2",4))) {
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
    const G3BindingOp *ops=data.bytes;
    NSUInteger count=data.length/sizeof(*ops);
    MTLRenderStages stageMask=table==g_vt ? MTLRenderStageVertex : MTLRenderStageFragment;
    // nxnative encode_args: reuse the immutable block for the same pass
    // and stage. GNM has no NVN binding generation: compare the generated
    // bytes, never skip a guest descriptor, uniform or resource read.
    uint32_t words[256]={0};
    const float viewport[4]={8192,8192,8192,8192};
    if (stage->flat) memcpy(words,stage->viewport,sizeof(stage->viewport));
    else memcpy(words,viewport,sizeof(viewport));
    // Equal physical and logical sizes give a 1:1 fragment-coordinate
    // transform. The compiled shader divides these fields directly.
    if (!stage->nativePS) words[29]=words[30]=(uint32_t)(base.width | (base.height<<16)) ?: 0x10001;
    uint32_t *sizes=words+192;
    G3Range buffers[12]={};
    unsigned byteCount[12]={};
    NSUInteger minLength[12]={};
    uint32_t unsafeSlots=0;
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
            byteCount[i]=sizes[1+i]=words[14+i]=(uint32_t)size;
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
        // gcn_recompiler.h gcn_push_data::buf_sizes begins at byte 56.
        if (stage->nativePS) words[14+i]=limit;
        enc_r_args(nil,stageMask,buffers[i].gpuAddress,i+1);
    }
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
            id<MTLTexture> texture=[self material:t multisample:op->textureType==MTLTextureType2DMultisample];
            if (base && (texture.parentTexture ?: texture)==base) {
                texture=[self readableCopy:texture];
                if ((t[3]&4095)==0xf2e) texture=g3BGR(texture,texture.pixelFormat);
            }
            if (!texture || texture.textureType!=op->textureType) {
                stage->textureMismatch=texture!=nil;
                g3IndexedDiagnostic=(__typeof__(g3IndexedDiagnostic)){__LINE__,1,(unsigned)index,(int)op->textureType,
                    texture ? (int)texture.textureType : -1};
                g3RenderLog("gnm-stage-texture-error index=%lu expected=%lu actual=%ld guest_type=%u guest_format=%u missing=%u",
                    (unsigned long)index,(unsigned long)op->textureType,texture ? (long)texture.textureType : -1L,
                    t[3]>>28,(t[1]>>20)&63,texture==nil);
                return NO;
            }
            if (g3TableImage(table,index,texture.gpuResourceID,NO,texture)) {
                [objects addObject:texture];
                [set addAllocation:texture.parentTexture ?: texture];
            }
#if G3_SHADOW_METADATA_SCOUT
            uintptr_t observed=((uintptr_t)t[0]|((uintptr_t)(t[1]&63)<<32))<<8;
            if(g3ScoutActive() && stageMask==MTLRenderStageFragment &&
               observed==G3_SHADOW_MASK_ADDRESS && (g3Tables[1].images & (1u<<index)) &&
               g3Tables[1].textureOwners[index]==texture &&
               g3Tables[1].textures[index]._impl==texture.gpuResourceID._impl) {
                g3ScoutView=texture;g3ScoutSlot=(unsigned)index;++g3ScoutBindings;
            }
            if(g3ScoutActive() && g3ScoutNomination && observed==g3ScoutNomination &&
               (t[2]&16383)+1==1280 && ((t[2]>>14)&16383)+1==720 &&
               ((t[1]>>20)&63)==10 && (t[3]>>28)==14 && (t[3]&4095)==0xf2e &&
               stageMask==MTLRenderStageFragment && (g3Tables[1].images & (1u<<index)) &&
               g3Tables[1].textureOwners[index]==texture &&
               g3Tables[1].textures[index]._impl==texture.gpuResourceID._impl) {
                g3ScoutDynamicView=texture;g3ScoutDynamicSlot=(unsigned)index;++g3ScoutDynamicBindings;
                if(index==3) {g3ScoutSlot3View=texture;++g3ScoutSlotSeen[0];}
                if(index==4) {g3ScoutSlot4View=texture;++g3ScoutSlotSeen[1];}

            }
#endif
            if (!stage->nativePS) {
                unsigned word;
                if (!g3AuxTextureWord(stage->base,stage->buffers,index,&word))
                    return g3BindError(stage,__LINE__,index);
                words[word]=texture.width|(texture.height<<16);
            }
            continue;
        }
        if (op->type==MTLBindingTypeSampler && index<stage->samplers) {
            if (probe) g3TextureProbeBytes(probe,stage->descriptors+stage->samplerAt[index],4*sizeof(uint32_t));
            id<MTLSamplerState> sampler=[self materialSampler:stage->descriptors+stage->samplerAt[index]];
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
    G3Range aux=*block;
    if (!aux.contents || memcmp(aux.contents,words,sizeof(words))) {
        aux=[self snapshot:0 bytes:sizeof(words)];
        if (!aux.contents) return g3BindError(stage,__LINE__,UINT_MAX);
        memcpy(aux.contents,words,sizeof(words));
        *block=aux;
    }
    enc_r_args(nil,stageMask,aux.gpuAddress,0);
    enc_r_args(nil,stageMask,aux.gpuAddress+768,25);
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
    if(g3GaiaBenchD2Capture && stageMask==MTLRenderStageFragment) {
        unsigned n=0, word=0;
        const void *alias=NULL;
        for(NSUInteger k=0;k<count;k++) {
            const G3BindingOp *op=ops+k;
            if(!op->used || op->type!=MTLBindingTypeBuffer || op->index!=2) continue;
            if(op->nameKind!=G3BindConstant || op->number<stage->base) { n+=2; continue; }
            unsigned i=op->number-stage->base;
            ++n;
            if(i<stage->buffers && op->bufferSize==sizeof(g3GaiaBenchD2Input.alias) &&
               buffers[i].length>=sizeof(g3GaiaBenchD2Input.alias)) alias=buffers[i].contents;
        }
        if(!stage->nativePS && n==1 && alias && g3AuxTextureWord(stage->base,stage->buffers,3,&word) ) {
            // Proved by static offsetof asserts with the exact Metal translation
            // of both byte-matched D2 variants. Keep renderer word separate.
            g3GaiaBenchD2Input.scene=words[31]; g3GaiaBenchD2Input.logicalScene=words[32];
            g3GaiaBenchD2Input.logicalSlot3=words[38];
            g3GaiaBenchD2AdapterWord=word;
            memcpy(g3GaiaBenchD2Aux,words+29,sizeof g3GaiaBenchD2Aux);
            g3GaiaBenchD2Input.sizeInBytes=sizes[1]; g3GaiaBenchD2Input.offsetWord=words[20];
            memcpy(g3GaiaBenchD2Input.alias,alias,sizeof g3GaiaBenchD2Input.alias);
            g3GaiaBenchD2Bound=YES;
        }
    }
#endif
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
#if G3_SHADOW_METADATA_SCOUT
    g3ScoutOwnedStore=batch==g3ScoutNominatedPass && batch->colorAddress==g3ScoutNomination &&
                      g3ScoutRoot && g3TextureRoot(batch.base)==g3ScoutRoot;
    [self scoutAttachment:batch.base address:batch->colorAddress role:"indexed-primary"
                     pass:batch->scoutPass load:batch->scoutLoad store:batch->scoutStore];
#endif
    [self noteColorWrite:batch.base address:batch->colorAddress];
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
    if(g3GaiaBenchEnabled() && _textureUsageMode==G3TextureExactColor && batch->scoutPass &&
       g3ScoutNominationFrame==g3ShadowScoutOutput() && batch->colorAddress==g3ScoutNomination) {
        G3TextureTargetStamp stamp={0};
        const BOOL mapped=[_replay shadowObservedStamp:&stamp address:batch->colorAddress];
        static unsigned attachmentRows;
        if(attachmentRows<8) {
            ++attachmentRows;
            fprintf(stderr,"gaia-bench-attachment frame=%u order=%u pass=%u store=%u base_pf=%lu attachment_pf=%lu "
                    "attached_samples=%lu attached_type=%lu same_root=%u canonical_root=%u mapped=%u roi_verified=0\n",
                    g3ShadowScoutOutput(),g3ScoutOrder,batch->scoutPass,batch->scoutStore,
                    (unsigned long)batch.base.pixelFormat,(unsigned long)batch.targetView.pixelFormat,
                    (unsigned long)batch.targetView.sampleCount,(unsigned long)batch.targetView.textureType,
                    g3TextureRoot(batch.base)==g3TextureRoot(batch.targetView),
                    g3TextureRoot(batch.targetView)==g3ScoutRoot,mapped);
        }
        if(mapped) {
            const G3GaiaExactStore exact={
                .canonicalRoot=(uintptr_t)(__bridge void *)g3ScoutRoot,
                .registeredRoot=(uintptr_t)(__bridge void *)g3TextureRoot(G3_SURFACE_GET(batch->colorAddress)),
                .writtenRoot=(uintptr_t)(__bridge void *)g3TextureRoot(batch.base),
                .attachedRoot=(uintptr_t)(__bridge void *)g3TextureRoot(batch.targetView),
                .attachmentTransfer=g3GaiaBenchTransfer(batch.targetView.pixelFormat),
                .typedAttachment=batch.targetView.width==1280 && batch.targetView.height==720 &&
                    batch.targetView.textureType==MTLTextureType2DMultisample && batch.targetView.sampleCount==2,
                .lo=stamp.lo,.hi=stamp.hi,.generation=stamp.map,.order=g3ScoutOrder,
                .versionless=!stamp.content,
                .encoderColorStore=batch->scoutStore==MTLStoreActionStore || batch->scoutStore==MTLStoreActionStoreAndMultisampleResolve,
                .noAdaptiveToken=g3TextureContent(batch.base)==nil};
            if(g3_gaia_exact_store(exact)) {
                g3ScoutProducerEffect=g3ScoutEffectNext();
                g3ScoutProducerStamp=g3ScoutStamp(stamp);
                g3GaiaBenchProducerTransfer=exact.attachmentTransfer;
                if(g3ScoutProducerEffect)
                    fprintf(stderr,"feet-effect id=%u kind=exact-color-producer frame=%u order=%u pass=%u "
                            "store=%u generation=%llu last_submit=%llu base_pf=%lu attachment_pf=%lu adaptive_token=not-applicable completeness=unknown\n",
                            g3ScoutProducerEffect,g3ShadowScoutOutput(),g3ScoutOrder,batch->scoutPass,batch->scoutStore,
                            (unsigned long long)stamp.map,(unsigned long long)stamp.lastWrite,
                            (unsigned long)batch.base.pixelFormat,(unsigned long)batch.targetView.pixelFormat);
            }
        }
    }
#endif
#if G3_SHADOW_METADATA_SCOUT
    g3ScoutOwnedStore=NO;
    [self scoutAttachment:batch.secondary address:batch->secondAddress role:"indexed-secondary"
                     pass:batch->scoutPass load:batch->scoutSecondaryLoad store:batch->scoutSecondaryStore];
    if (!batch->discardDepth && !batch->stencilOnly)
        [self scoutAttachment:batch.depth address:batch->depthAddress role:"indexed-depth"
                         pass:batch->scoutPass load:-1 store:-1];
#endif
    [self noteColorWrite:batch.secondary address:batch->secondAddress];
    if (!batch->discardDepth && !batch->stencilOnly)
        [self noteColorWrite:batch.depth address:batch->depthAddress];

#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutNomination && (batch->colorAddress==g3ScoutNomination || batch->secondAddress==g3ScoutNomination)) {
        if(g3ScoutRosterNext()) fprintf(stderr,
            "feet-roster kind=pass-end frame=%u order=%u pass=%u load=%u store=%u primary_owner=%d roster_complete=0\n",
            g3ShadowScoutOutput(),g3ScoutOrder,batch->scoutPass,batch->scoutLoad,batch->scoutStore,
            batch->colorAddress==g3ScoutNomination && g3TextureRoot(batch.base)==g3ScoutRoot);

        if(batch!=g3ScoutNominatedPass || g3TextureRoot(batch.base)!=g3ScoutRoot) g3ScoutWriter("foreign-indexed-pass");
        else {
            G3TextureTargetStamp stamp={0};
            if([_replay shadowObservedStamp:&stamp address:g3ScoutNomination]) {
                g3ScoutLineage.producer=g3ScoutStamp(stamp);g3ScoutLineage.stored=true;
            }
        }
    }
#endif

    // A query can span multiple passes or submissions. Add only the tail
    // not already attached to a ZPASS event in this encoder.
    if (batch.visibility && ![_replay consumeVisibility:batch.draws]) return NO;
    if (batch.visibility && batch.draws>batch->counted &&
        ![_replay visibility:batch.visibility from:batch->visibilityStart+batch->counted
            count:batch.draws-batch->counted event:0]) return NO;
    [_replay encoded:batch.objects];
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
    if (!g3LiveResolve(_liveShaders,G3LiveCompileIfMissing,vertex,program,draw->context,draw->shader,g3LiveRead,NULL,
                       stage,&live,why,sizeof(why))) {
        NSLog(@"GNM translation failed %016llx %s",(unsigned long long)program,why);
        g3_render_shader_failure(!vertex,program,"translation-failed",NULL);
        return nil;
    }
    id<MTLLibrary> library=[self registeredLiveLibrary:live error:error];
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
            (base.width!=draw->width || base.height!=draw->height)) base=nil;
        unsigned samples=hostSamples(draw->color_samples,_singleSample);
        if (_singleSample && slot==16 && [_twoSampleSurfaces containsObject:@(draw->address)]!=(draw->color_samples==2)) base=nil;
        id<MTLTexture> exposurePrior=incompleteExposure ? base : nil;
        if (incompleteExposure && base && (base.pixelFormat!=MTLPixelFormatRG16Float ||
            base.width!=draw->width || base.height!=draw->height)) base=nil;
        if ((!base || base.sampleCount!=samples || base.width<draw->width ||
             base.height<draw->height) && slot==16 && !(c[0x1e0]&(1u<<30))) base=[self surface:draw];
        if (!base || base.sampleCount!=samples || base.width<draw->width || base.height<draw->height) return g3DrawError(draw,__LINE__);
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
        if (!depthOwnerOK || depth.width<draw->width || depth.height<draw->height ||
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
    G3Pass *batch=_pass;
    if (!batch) {
        batch=[G3Pass new];
        if (_useUniformSnapshots) g3UniformBegin(&_uniform);
        batch->splits=splits;
        batch.objects=[NSMutableArray array];
        batch.set=_replay.residency;
        batch.base=base;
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
        streamAddress[i]=data.gpuAddress;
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
        options.shaderReflection=MTL4ShaderReflectionBindingInfo;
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

        void *owner=(__bridge_retained void *)pipeline;
        if (g3PsoResidentPut(&_drawPipelines,&key,owner,g3DropPipeline,g3DrawPsoUnindex,
                            (__bridge void *)_drawLiveKeys))
            g3DrawPsoIndexKey(_drawLiveKeys,&key);
        else g3DropPipeline(owner);
    }
    if (incompleteExposure && !g3IncompleteVertexReadOnly(pipeline.reflection)) {
        g3_render_shader_failure(false,draw->vs,"layout-rejected","incomplete-list-vertex-access");
        return g3DrawError(draw,__LINE__);
    }
    g3PrepareDraw(!batch.encoder,v,f,pipeline);
    if (adjusted) enc_r_args(nil,MTLRenderStageVertex,transform.gpuAddress,28);
    for (unsigned i=0;i<vertex.attributeCount;i++) enc_r_vbuf_vb(nil,g3VertexSlot(i),streamAddress[i]);
    if (!_bindingPlans) _bindingPlans=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsWeakMemory|NSPointerFunctionsObjectPointerPersonality
                                                           valueOptions:NSPointerFunctionsStrongMemory];
    NSArray *plans=[_bindingPlans objectForKey:pipeline];
    if (!plans) {
        NSArray *vp=g3BindingStagePlan(pipeline.reflection.vertexBindings);
        NSArray *fp=g3BindingStagePlan(pipeline.reflection.fragmentBindings);
        if (!vp || !fp) {
            const bool frag=vp!=nil;
            g3_render_shader_failure(frag,frag ? draw->ps : draw->vs,"layout-rejected","reflection-layout-rejected");
            g3_render_indexed_resource_failure(frag,draw->vs,draw->ps,frag ? fragmentVariant : variantIndex,__LINE__,4,0,-1,-1);
            return g3DrawError(draw,__LINE__);
        }
        plans=@[vp,fp];
        [_bindingPlans setObject:plans forKey:pipeline];
    }
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
    if(g3GaiaBenchEnabled() && g3ScoutActive()) {
        g3ScoutSlotSeen[0]=g3ScoutSlotSeen[1]=0;
        g3ScoutSlot3View=g3ScoutSlot4View=nil;
    }
#endif
    BOOL vertexBound=[self bindStage:&vertex plan:plans[0] table:v objects:objects set:set output:base cached:&batch->auxiliary[0]
        probe:probe
    ];
#if G3_SHADOW_METADATA_SCOUT
    g3ScoutView=nil;g3ScoutBindings=0;g3ScoutDynamicView=nil;g3ScoutDynamicBindings=0;
    g3ScoutSlot3View=nil;g3ScoutSlot4View=nil;
    g3ScoutSlotSeen[0]=g3ScoutSlotSeen[1]=0;
#endif
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
    NSString *d2Original=fs->name[fragmentVariant];
    NSString *d2Alias=(fragmentVariant || !d2Original) ? nil : _variants[d2Original];
    NSString *d2Function=d2Alias ?: d2Original;
    g3GaiaBenchD2Bound=NO;
    g3GaiaBenchD2Capture=g3GaiaBenchEnabled() && g3ScoutActive() && !livePS &&
        !(!d2Alias && !fragmentVariant && [_supplementNames containsObject:d2Original]) &&
        ([d2Function isEqualToString:@"g3_3ea8243dc299f63d_1"] || [d2Function isEqualToString:@"g3_3ea8243dc299f63d_2"]);
#endif
    BOOL fragmentBound=vertexBound && [self bindStage:&fragment plan:plans[1] table:f objects:objects set:set output:base cached:&batch->auxiliary[1]
        probe:probe
    ];
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
    g3GaiaBenchD2Capture=NO;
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
        id<MTL4RenderCommandEncoder> encoder=[commands renderCommandEncoderWithDescriptor:pass];
        if (!encoder) return g3DrawError(draw,__LINE__);
        orderedRender(encoder);
        g3ProfileStart(encoder,'R',pass);
        g3ProfileProgram(encoder,"first-ps",draw->ps,draw->width,draw->height,1);
        [encoder setArgumentTable:v atStages:MTLRenderStageVertex];
        [encoder setArgumentTable:f atStages:MTLRenderStageFragment];
        batch.commands=commands;
#if G3_SHADOW_METADATA_SCOUT
        BOOL captureScoutPass=g3ScoutActive();
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_AUTOSAMPLE && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
        extern BOOL g3GaiaShadowCanArm(unsigned);
        if(g3GaiaBenchEnabled() && draw->vs==G3_SHADOW_RECEIVER_VS && draw->ps==G3_SHADOW_RECEIVER_PS &&
           g3GaiaShadowCanArm(g3ShadowScoutOutput()))
            captureScoutPass=YES;
#endif
        if(captureScoutPass) {
            batch->scoutPass=++g3ScoutPasses;
            batch->scoutLoad=(unsigned)pass.colorAttachments[0].loadAction;
            batch->scoutStore=(unsigned)pass.colorAttachments[0].storeAction;
            batch->scoutSecondaryLoad=second ? (int)pass.colorAttachments[1].loadAction : -1;
            batch->scoutSecondaryStore=second ? (int)pass.colorAttachments[1].storeAction : -1;

        }
#endif
        batch.encoder=encoder;
        _pass=batch;
    }
    id<MTL4RenderCommandEncoder> encoder=batch.encoder;
#if G3_INTERNAL_RASTER_METRICS
    g3RasterMetrics("indexed",target,depth,slot,draw->width,draw->height,vp,c[0xc]&0x7fff,(c[0xc]>>16)&0x7fff);
#endif
    g3ApplyDraw(encoder,pipeline,depthState,draw,vp,symmetric);
    if (draw->samples_passed) {
        enc_r_visibility(encoder,MTLVisibilityResultModeCounting,(batch->visibilityStart+batch.draws)*8);
    }
    MTLPrimitiveType primitive=draw->strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
    if (ib.contents) [encoder drawIndexedPrimitives:primitive indexCount:draw->index_count
            indexType:draw->index_size==2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
            indexBuffer:ib.gpuAddress indexBufferLength:length instanceCount:draw->instances
            baseVertex:(int32_t)offsets.vertex baseInstance:offsets.instance];
    else [encoder drawPrimitives:primitive vertexStart:offsets.vertex vertexCount:draw->index_count
                    instanceCount:draw->instances baseInstance:offsets.instance];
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
#if G3_SHADOW_METADATA_SCOUT
    if(g3ScoutActive()) {
        const unsigned order=++g3ScoutOrder,frame=g3ShadowScoutOutput();
        const G3ShadowReceiverMeta observed={
            .vs=draw->vs,.ps=draw->ps,.destination=draw->address,.count=draw->index_count,
            .mask=mask,.control=control,.blend=c[0x1e0],.stencil=stencil,.secondary=second!=nil,
            .color=target.width==1280 && target.height==720 && target.sampleCount==2 &&
                   target.pixelFormat==MTLPixelFormatBGRA8Unorm,
            .depth=depth && depth.pixelFormat==MTLPixelFormatDepth32Float_Stencil8 &&
                   depth.width==1280 && depth.height==720 && depth.sampleCount==2,
        };
        if(g3_shadow_receiver_candidate(observed)) {
            const unsigned reason=g3_shadow_receiver_reject(observed);
            // Address-free nominations remain provisional unless the actual
            // stored owner can be followed through its exact resolved binding.
            if(!(reason & ~G3ShadowWrongDestination)) {
                id<MTLTexture> root=g3TextureRoot(target);
                if(!g3ScoutNomination) {
                    g3ScoutNomination=draw->address;g3ScoutRoot=root;g3ScoutNominationFrame=frame;
                    g3ScoutNominatedPass=batch;g3ScoutLineage.unique=true;g3ScoutLineage.producerOrder=order;
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
                    if(g3GaiaBenchEnabled()) {
                        g3GaiaBenchDepth=depth; g3GaiaBenchDepthFrame=frame;
                        g3GaiaBenchFront=c[0x10c]; g3GaiaBenchBack=c[0x10d];
                        g3GaiaBenchControl=control; g3GaiaBenchStencilChanged=NO;
                    }
#endif
                    if(batch.draws!=1 || !root || g3TextureRoot(G3_SURFACE_GET(draw->address))!=root)
                        g3ScoutLineage.foreign=true;
                    fprintf(stderr,"feet-nomination frame=%u order=%u first_in_pass=%u role=candidate lineage=unknown\n",
                            frame,order,(unsigned)(batch.draws==1));
                }
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
                else if(g3GaiaBenchDepth && frame==g3GaiaBenchDepthFrame &&
                        (g3GaiaBenchDepth!=depth || g3GaiaBenchFront!=c[0x10c] ||
                         g3GaiaBenchBack!=c[0x10d] || g3GaiaBenchControl!=control))
                    g3GaiaBenchStencilChanged=YES;
#endif
                if(g3ScoutNomination!=draw->address || g3ScoutRoot!=root) {
                    if(!g3ScoutLineage.ambiguous)
                        fprintf(stderr,"feet-nomination frame=%u order=%u role=ambiguous lineage=rejected\n",frame,order);
                    g3ScoutLineage.ambiguous=true;
                }
            }
            if(g3ScoutReasonRecords<48) {
                ++g3ScoutReasonRecords;
                fprintf(stderr,"feet-receiver-reason frame=%u order=%u reject=%x vs_match=%d ps_match=%d "
                    "color_samples=%lu depth_samples=%lu stencil=%u mask=%x control=%x blend=%x "
                    "coverage=unknown baseline=unknown\n",frame,order,reason,
                    observed.vs==G3_SHADOW_RECEIVER_VS,observed.ps==G3_SHADOW_RECEIVER_PS,
                    (unsigned long)target.sampleCount,(unsigned long)depth.sampleCount,
                    observed.stencil,mask,control,c[0x1e0]);
            } else if(g3ScoutReasonRecords==48) {
                ++g3ScoutReasonRecords;fprintf(stderr,"feet-receiver-reason truncated=1 state=unknown\n");
            }
            if(!reason) {
                if(g3ScoutAnchorFrame!=frame)
                    fprintf(stderr,"feet-anchor frame=%u cohort=historical-packet-shape-only\n",frame);
                g3ScoutAnchorFrame=frame;g3ScoutExactOrder=order;
            }
        }
        if(g3ScoutNomination && (draw->address==g3ScoutNomination || batch->secondAddress==g3ScoutNomination) &&
           (!g3_shadow_receiver_candidate(observed) ||
            (g3_shadow_receiver_reject(observed) & ~G3ShadowWrongDestination) ||
            batch!=g3ScoutNominatedPass || g3TextureRoot(target)!=g3ScoutRoot))
            g3ScoutLineage.foreign=true;
        if(g3ScoutNomination && g3ScoutNominationFrame==frame &&
           (draw->address==g3ScoutNomination || batch->secondAddress==g3ScoutNomination ||
            (target && g3ScoutRoot && g3TextureRoot(target)==g3ScoutRoot)) && g3ScoutRosterNext())
            fprintf(stderr,"feet-roster kind=draw frame=%u order=%u pass=%u load=%u store=%u "
                "primary_owner=%d receiver_reject_without_address=%x control=%x blend=%x mask=%x secondary=%d roster_complete=0\n",
                frame,order,batch->scoutPass,batch->scoutLoad,batch->scoutStore,
                draw->address==g3ScoutNomination && g3TextureRoot(target)==g3ScoutRoot,
                g3_shadow_receiver_reject(observed)&~G3ShadowWrongDestination,control,c[0x1e0],mask,second!=nil);
        if(g3ScoutNominationFrame==frame && draw->address!=g3ScoutNomination) {
            for(unsigned n=0;n<2;++n) {
                if(!g3ScoutSlotSeen[n] || g3ScoutSlotRows[n]>=8) continue;
                ++g3ScoutSlotRows[n];
                id<MTLTexture> view=n==0 ? g3ScoutSlot3View : g3ScoutSlot4View;
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
                if(!view && g3GaiaBenchEnabled()) fprintf(stderr,
                    "gaia-shadow-point status=unknown stage=weak-binding-view-gone frame=%u slot=%u\n",frame,n+3);
#endif
                id<MTLTexture> root=g3TextureRoot(view);
                BOOL typedColor=view.pixelFormat==MTLPixelFormatBGRA8Unorm;
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
                if(g3GaiaBenchEnabled()) typedColor=g3GaiaBenchTransfer(view.pixelFormat)!=G3GaiaTransferUnknown;
#endif
                BOOL direct=root && root==g3ScoutRoot && view.textureType==MTLTextureType2DMultisample &&
                    view.sampleCount==2 && typedColor;
                BOOL resolved=root && root==g3ScoutResolved && view.textureType==MTLTextureType2D &&
                    view.sampleCount==1 && typedColor;
                G3TextureTargetStamp stamp={0};
                const BOOL known=[_replay shadowObservedStamp:&stamp address:g3ScoutNomination];
                const unsigned effect=g3ScoutEffectNext();
                if(!effect) continue;
                const unsigned producer=n==0 ? g3ScoutResolveFromEffect : g3ScoutProducerEffect;
                const unsigned resolve=n==0 && resolved ? g3ScoutResolveEffect : 0;
                const G3ShadowStamp source=n==0 ? g3ScoutResolveFromStamp : g3ScoutProducerStamp;
                const G3ShadowSlotState qualified=g3_shadow_slot_source(n+3,g3ScoutSlotSeen[n],direct,resolved,
                                                    producer,resolve,effect,source,g3ScoutStamp(stamp));
#if TARGET_OS_OSX && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
                const BOOL orderedSlot3=n==0 && qualified==G3SlotOrderedCandidate && known && g3ScoutSlotSeen[0]==1;
                const BOOL exactBinding=orderedSlot3 && g3GaiaBenchD2Bound && g3ScoutSlot3View==view;
                const BOOL open=orderedSlot3 && g3GaiaBenchEnabled() && g3GaiaBenchFrameOpen(frame);
                const BOOL exactD2=g3_gaia_d2_can_observe(g3GaiaBenchEnabled(),orderedSlot3,exactBinding,open);
                // An independent ABI witness is about this draw's actual slot 3.
                // Neither the earlier MSAA slot-4 pin nor the GPU probe authorizes it.
                BOOL independentRA=NO;
                if(open && !g3GaiaBenchD2Reported && (exactD2 || g3GaiaBenchD2Attempts<8)) {
                    ++g3GaiaBenchD2Attempts;
                    fprintf(stderr,"gaia-bench-d2-input frame=%u order=%u slot=3 function=%s reason=%s "
                        "producer=%u resolve=%u width=%lu height=%lu format=%lu slot4_required=0\n",
                        frame,order,livePS ? "live" : d2Function.UTF8String ?: "missing",
                        exactD2 ? "exact-bind" : "function-or-binding-unproven",producer,resolve,
                        (unsigned long)view.width,(unsigned long)view.height,(unsigned long)view.pixelFormat);
                    if(exactD2) {
                        g3GaiaBenchD2Reported=YES;
                        independentRA=g3GaiaBenchD2Describe(frame,order,view);
                    }
                }
                if(qualified==G3SlotOrderedCandidate && !g3GaiaBenchDone && g3GaiaBenchEnabled()) {
                    if(n==1) {
                        g3GaiaBenchRememberSlot4(view,frame,producer,source);
                    } else {
                        // The table cache and scout only remember resource identities. Replay
                        // may release the precise view at pass close/completion even if its
                        // registered MSAA root survives. Keep these actual bindings alive.
                        G3GaiaPinState pin=G3GaiaViewMissing;
                        id<MTLTexture> __attribute__((objc_precise_lifetime)) pinnedMS=g3GaiaBenchPinSlot4(frame,producer,source,&pin);
                        id<MTLTexture> __attribute__((objc_precise_lifetime)) pinnedResolve=view;
                        id<MTLTexture> __attribute__((objc_precise_lifetime)) pinnedDepth=g3GaiaBenchDepth;
                        if(!pinnedMS) fprintf(stderr,
                            "gaia-shadow-point status=unknown stage=%s frame=%u producer=%u\n",
                            pin==G3GaiaViewChanged ? "slot4-owner-mismatch" : "slot4-view-not-held",frame,producer);
                        if(pinnedMS && !g3_gaia_accounted_slots(g3GaiaBenchSlotTransfers(pinnedMS,pinnedResolve)))
                            pinnedMS=nil;  // Do not let an incompatible earlier view block exact D2 slot 3.
                        if(independentRA || pinnedMS) {
                            const BOOL intermediateStore=slot==16 && _pass==batch && batch->scoutPass &&
                                batch->scoutStore==MTLStoreActionStore && batch->colorAddress==draw->address &&
                                target && g3TextureRoot(target)==g3TextureRoot(batch.base);
                            const unsigned outputPass=batch->scoutPass;
                            const uintptr_t outputAddress=draw->address;
                            G3TextureTargetStamp outputBefore={0};
                            const BOOL outputBeforeKnown=intermediateStore &&
                                [_replay shadowObservedStamp:&outputBefore address:outputAddress];
                            g3GaiaBenchDone=YES;
                            g3GaiaBenchForgetSlot4(frame);
                            fprintf(stderr,"gaia-shadow-point stage=%s frame=%u order=%u producer=%u resolve=%u pinned_views=%u\n",
                                    pinnedMS ? "paired-bound" : "slot3-bound",frame,order,producer,resolve,pinnedMS ? 2u : 1u);
                            if(![self finishGeometry:G3Readback error:error]) {
                                g3GaiaBenchReject("finish-consumer",error ? *error : nil);
                                return g3DrawError(draw,__LINE__);
                            }
                            const BOOL beforeEffect=g3ScoutProducerEffect==producer;
                            G3TextureTargetStamp before={0};
                            const BOOL beforeKnown=[_replay shadowObservedStamp:&before address:g3ScoutNomination];
                            const BOOL beforeStamp=beforeKnown && g3_shadow_stamp_equal(source,g3ScoutStamp(before));
                            if(!beforeEffect || !beforeStamp) fprintf(stderr,
                                "gaia-shadow-point status=unknown stage=before-drain producer_same=%u map_known=%u stamp_same=%u\n",
                                beforeEffect,beforeKnown,beforeStamp);
                            else if(![self drain:error]) {
                                g3GaiaBenchReject("drain-consumer",error ? *error : nil);
                                return g3DrawError(draw,__LINE__);
                            } else {
                                BOOL afterEffect=g3ScoutProducerEffect==producer;
                                BOOL afterRoot=g3TextureRoot(G3_SURFACE_GET(g3ScoutNomination))==g3ScoutRoot &&
                                    (!pinnedMS || g3TextureRoot(pinnedMS)==g3ScoutRoot) && g3TextureRoot(pinnedResolve)==g3ScoutResolved;
                                G3TextureTargetStamp after={0};
                                BOOL afterKnown=[_replay shadowObservedStamp:&after address:g3ScoutNomination];
                                BOOL afterStamp=afterKnown && g3_shadow_stamp_equal(source,g3ScoutStamp(after));
                                BOOL frameOpen=g3GaiaBenchFrameOpen(frame);
                                if(!afterKnown && afterEffect && afterRoot && frameOpen) {
                                    // Waiting for GPU completion can publish normal CP writes.
                                    // The next real material bind folds this same queue before
                                    // checking validity. Do that once, then demand two exact stamps.
                                    G3TextureTargetStamp folded={0};
                                    G3ShadowPostedWrites writes={0};
                                    const BOOL foldedKnown=[_replay shadowBenchFoldStamp:&folded address:g3ScoutNomination
                                                                           postedWrites:&writes];
                                    afterKnown=[_replay shadowObservedStamp:&after address:g3ScoutNomination];
                                    afterStamp=g3_gaia_after_drain_recheck(source,foldedKnown,g3ScoutStamp(folded),
                                                                         afterKnown,g3ScoutStamp(after));
                                    afterEffect=g3ScoutProducerEffect==producer;
                                    afterRoot=g3TextureRoot(G3_SURFACE_GET(g3ScoutNomination))==g3ScoutRoot &&
                                        (!pinnedMS || g3TextureRoot(pinnedMS)==g3ScoutRoot) && g3TextureRoot(pinnedResolve)==g3ScoutResolved;
                                    frameOpen=g3GaiaBenchFrameOpen(frame);
                                    fprintf(stderr,"gaia-shadow-point stage=post-drain-write-fold pending_before=%llu consumed=%llu pending_after=%llu "
                                            "overflow_before=%u overflow_after=%u folded_known=%u readonly_known=%u "
                                            "stamp_same=%u root_same=%u producer_same=%u frame_open=%u\n",
                                            (unsigned long long)writes.pendingBefore,(unsigned long long)writes.consumed,
                                            (unsigned long long)writes.pendingAfter,writes.overflowBefore,writes.overflowAfter,
                                            foldedKnown,afterKnown,afterStamp,afterRoot,afterEffect,frameOpen);
                                }
                                if(intermediateStore) {
                                    G3TextureTargetStamp saved={0};
                                    id<MTLTexture> root=g3TextureRoot(target);
                                    const BOOL same=root && g3TextureRoot(G3_SURFACE_GET(outputAddress))==root;
                                    const BOOL known=same && [_replay shadowObservedStamp:&saved address:outputAddress];
                                    const BOOL advanced=known && outputBeforeKnown && saved.lo==outputBefore.lo &&
                                        saved.hi==outputBefore.hi && saved.map==outputBefore.map &&
                                        saved.lastWrite>outputBefore.lastWrite;
                                    fprintf(stderr,"gaia-bench-d2-intermediate frame=%u order=%u pass=%u root=%llu view=%llu "
                                        "address=%llx lo=%llx hi=%llx generation=%llu before=%llu after=%llu "
                                        "format=%lu stamp_known=%u same_root=%u write_advanced=%u store=1 lineage=unknown\n",
                                        frame,order,outputPass,root.gpuResourceID._impl,target.gpuResourceID._impl,
                                        (unsigned long long)outputAddress,(unsigned long long)saved.lo,(unsigned long long)saved.hi,
                                        (unsigned long long)saved.map,(unsigned long long)outputBefore.lastWrite,(unsigned long long)saved.lastWrite,
                                        (unsigned long)target.pixelFormat,known,same,advanced);
                                }
                                if(!afterEffect || !afterRoot || !afterStamp || !frameOpen) fprintf(stderr,
                                    "gaia-shadow-point status=unknown stage=after-drain producer_same=%u root_same=%u map_known=%u stamp_same=%u frame_open=%u\n",
                                    afterEffect,afterRoot,afterKnown,afterStamp,frameOpen);
                                else {
                                    g3GaiaBenchProduced=[self gaiaBenchRead:pinnedMS resolved:pinnedResolve stencilOwner:pinnedDepth
                                                                         frame:frame producer:producer resolveEvent:resolve stamp:source
                                                                          d2Input:exactD2 ? &g3GaiaBenchD2Input : NULL];
                                    if(g3GaiaBenchProduced)
                                        g3GaiaBenchNoteGroundConsumer(frame,order,producer,resolve,draw->vs,draw->ps,slot,mask,target,
                                            color && slot<16 && target && g3TextureRoot(target)==g3TextureRoot(_targets[slot]));
                                }
                            }
                        }
                    }
                }
#endif
                fprintf(stderr,"feet-slot-chain id=%u frame=%u order=%u slot=%u producer=%u resolve=%u "
                        "state=%u map_known=%u generation=%llu last_submit=%llu capture_visibility=unknown\n",
                        effect,frame,order,n+3,producer,resolve,qualified,known,
                        (unsigned long long)stamp.map,(unsigned long long)stamp.lastWrite);
            }
        }
        if(!g3ScoutDynamicPrinted && g3ScoutDynamicBindings && g3ScoutNominationFrame==frame &&
           draw->address!=g3ScoutNomination) {
            g3ScoutDynamicPrinted=YES;
            id<MTLTexture> view=g3ScoutDynamicBindings==1 ? g3ScoutDynamicView : nil;
            id<MTLTexture> root=g3TextureRoot(view);
            G3TextureTargetStamp stamp={0};
            const BOOL known=[_replay shadowObservedStamp:&stamp address:g3ScoutNomination];
            g3ScoutLineage.consumerOrder=order;
            g3ScoutLineage.bindingUnique=view!=nil;
            g3ScoutLineage.sameRoot=root && root==g3ScoutRoot;
            g3ScoutLineage.sameResolve=root && root==g3ScoutResolved;
            g3ScoutLineage.typedView=known && view && view.width==1280 && view.height==720 &&
                view.pixelFormat==MTLPixelFormatBGRA8Unorm &&
                ((g3ScoutLineage.sameRoot && view.textureType==MTLTextureType2DMultisample && view.sampleCount==2) ||
                 (g3ScoutLineage.sameResolve && view.textureType==MTLTextureType2D && view.sampleCount==1));
            g3ScoutLineage.consumer=g3ScoutStamp(stamp);
            const unsigned effect=g3ScoutEffectNext();
            if(effect)
                fprintf(stderr,"feet-effect id=%u kind=binding frame=%u order=%u resolve_event=%u typed=%u "
                        "slot=%d map_known=%u generation=%llu last_submit=%llu completeness=unknown\n",
                        effect,frame,order,g3ScoutLineage.sameResolve ? g3ScoutResolveEffect : 0,
                        g3ScoutLineage.typedView,view ? (int)g3ScoutDynamicSlot : -1,known,
                        (unsigned long long)stamp.map,(unsigned long long)stamp.lastWrite);
            fprintf(stderr,"feet-linked-application frame=%u order=%u state=%u slot=%d mapping_known=%d "
                "same_root=%d same_resolve=%d writes=%llu roster_complete=0 coverage=unknown baseline=unknown\n",
                frame,order,(unsigned)g3_shadow_lineage(g3ScoutLineage),view?(int)g3ScoutDynamicSlot:-1,known,
                g3ScoutLineage.sameRoot,g3ScoutLineage.sameResolve,(unsigned long long)stamp.lastWrite);
        }
        if(!g3ScoutApplicationPrinted && g3ScoutBindings &&
           (draw->address==G3_SHADOW_COLOR_ADDRESS || batch->secondAddress==G3_SHADOW_COLOR_ADDRESS)) {
            g3ScoutApplicationPrinted=YES;
            G3ShadowBindingState state=g3_shadow_binding_state(g3ScoutBindings);
            id<MTLTexture> bound=state==G3ShadowUnique ? g3ScoutView : nil;
            id<MTLTexture> owner=G3_SURFACE_GET(G3_SHADOW_MASK_ADDRESS);
            const BOOL sameOwner=bound && owner && g3TextureRoot(bound)==g3TextureRoot(owner);
            G3TextureContent *content=sameOwner ? g3TextureContent(owner) : nil;
            fprintf(stderr,"feet-fragment-application frame=%u order=%u state=%s prior_same_frame=%u "
                "slot=%d type=%lu samples=%lu format=%lu owner_match=%d epoch_kind=%s owner_epoch=%llu "
                "coverage=unknown baseline=unknown lineage=unknown\n",frame,order,
                bound?"unique":state==G3ShadowAmbiguous?"ambiguous":"missing",g3ScoutAnchorFrame==frame && g3ScoutExactOrder<order?g3ScoutExactOrder:0,
                bound?(int)g3ScoutSlot:-1,(unsigned long)bound.textureType,(unsigned long)bound.sampleCount,
                (unsigned long)bound.pixelFormat,sameOwner,content?"owner-local":"unknown",
                (unsigned long long)(content?content->epoch:0));
        }
        if(g3ScoutAnchorFrame==g3ShadowScoutOutput() && (draw->address==G3_SHADOW_COLOR_ADDRESS || batch->secondAddress==G3_SHADOW_COLOR_ADDRESS)) {
            unsigned seq=g3ScoutNext();
            if(seq) {
                id<MTLTexture> view=g3ScoutBindings==1 ? g3ScoutView : nil;
                fprintf(stderr,"feet-census seq=%u kind=geometry frame=%u vs=%016llx ps=%016llx indices=%u "
                    "boundSlot=%d view=%llu parent=%llu samples=%lu type=%lu format=%lu target=%llu depth=%llu "
                    "control=%x blend=%x clear=%d discard=%d scissor=%x,%x generation=unknown coverage=unknown baseline=unknown\n",
                    seq,g3ShadowScoutOutput(),(unsigned long long)draw->vs,(unsigned long long)draw->ps,draw->index_count,
                    view?(int)g3ScoutSlot:-1,view.gpuResourceID._impl,view.parentTexture.gpuResourceID._impl,
                    (unsigned long)view.sampleCount,(unsigned long)view.textureType,(unsigned long)view.pixelFormat,
                    target.gpuResourceID._impl,depth.gpuResourceID._impl,control,c[0x1e0],
                    batch->cleared,batch->discardDepth,c[0xc],c[0xd]);
            }
        }
    }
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
        if (g3EopTraceEnabled) {
            g3MarkObservedSlot(slot,g3WorkerIngressJob(),&_renderedSlots);
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
            if(g3GaiaGroundMarkFrame && g3GaiaGroundMarkFrame==g3ShadowScoutOutput() && g3GaiaGroundMarkOrder==g3ScoutOrder)
                g3GaiaBenchNoteGroundWriter(g3GaiaGroundMarkFrame,g3GaiaGroundMarkOrder,g3CaptureObserved(g3WorkerIngressJob()));
#endif
        } else
#endif
        _renderedSlots|=1u<<slot;
    }
    return YES;
}

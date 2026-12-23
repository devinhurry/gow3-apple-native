// SPDX-License-Identifier: GPL-2.0-or-later
// Included in G3Screen. Read the GSR2 layout (ShaderCatalog) paired with the
// compiled Metal function. Static recipes describe locations, never live addresses.

static BOOL g3Read(uintptr_t address,void *out,size_t length) {
    if (!address || !length || length>64u*1024*1024 || !runtime_memory_is_mapped(address,length)) return NO;
    runtime_memory_read_backing(address,out,length);
    return YES;
}

static uintptr_t g3Address(const uint32_t *desc) {
    return desc[0] | ((uintptr_t)(desc[1]&255)<<32);
}

static uint64_t g3Word(const uint8_t *p) {
    uint64_t value;
    memcpy(&value,p,8);
    return value;
}

typedef struct {
    uint32_t descriptors[192];
    BOOL mapped;
    uint32_t attributes[12][4];
    unsigned attributeCount, buffers, images, samplers, base, incompatible;
    unsigned bufferAt[12], imageAt[12], samplerAt[12];
} G3Stage;

static BOOL g3Layout(NSData *recipe,uint64_t program,const uint32_t *ud,G3Stage *stage) {
    const uint8_t *p=recipe.bytes;
    unsigned words,count,extended=2;
    const uint8_t *attributes,*descriptors,*classes=NULL;
    if (recipe.length>=16 && !memcmp(p,"G3L2",4)) {
        if (g3Word(p+4)!=program) return NO;
        words=p[12]; stage->base=p[14]; count=p[15];
        unsigned resources=p[13], at=0;
        if (recipe.length!=16+resources*4+count*10) return NO;
        for (unsigned i=0;i<resources;i++) {
            const uint8_t *row=p+16+i*4;
            unsigned slot=row[1], start=row[2]|(row[3]<<8), size=row[0]==1 ? 8 : 4;
            if (at+size>192) return NO;
            if (slot==255) {
                if (start+size>16) return NO;
                memcpy(stage->descriptors+at,ud+start,size*4);
            } else {
                if (slot>14 || !g3Read(g3Address(ud+slot)+start*4,stage->descriptors+at,size*4)) return NO;
            }
            if (!row[0] && stage->buffers<12) stage->bufferAt[stage->buffers++]=at;
            else if (row[0]==1 && stage->images<12) stage->imageAt[stage->images++]=at;
            else if (row[0]==2 && stage->samplers<12) stage->samplerAt[stage->samplers++]=at;
            else return NO;
            at+=size;
        }
        descriptors=NULL;
        stage->mapped=YES;
        attributes=p+16+resources*4;
        classes=attributes+count*9;
    } else {
        if (recipe.length<48 || memcmp(p,"GSR2\2\0\0\0",8) || g3Word(p+16)!=program ||
            g3Word(p+8)!=((352ull<<32)|288) || g3Word(p+40)>128) return NO;
        words=(unsigned)g3Word(p+40);
        descriptors=p+48;
        // Neutral descriptors, walker metadata, binding bases, runtime state, bitset.
        unsigned at=48+words*4+16+12+288;
        if (recipe.length<at+8+128+8 || g3Word(p+at)!=128) return NO;
        stage->base=(uint32_t)g3Word(p+48+words*4+16+4);
        at+=8+128;
        count=0;
        attributes=NULL;
        if (g3Word(p+at)) {
            if (g3Word(p+at)!=40 || recipe.length<at+22 || g3Word(p+at+14)>12) return NO;
            count=(unsigned)g3Word(p+at+14);
            if (recipe.length<at+22+count*9) return NO;
            attributes=p+at+22;
            if (recipe.length<at+22+count*9+8+count*12 || g3Word(attributes+count*9)!=count) return NO;
            classes=attributes+count*9+8;
        }
    }
    if (words<16 || words>128 || (!stage->mapped && words%4) || count>12 || extended>14) return NO;
    stage->attributeCount=count;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *attr=attributes+i*9;
        if (attr[0]!=i || attr[3]>14 || attr[5] || attr[6] || attr[7] || attr[8]) return NO;
        uintptr_t table=g3Address(ud+attr[3]);
        if (!g3Read(table+4*attr[4],stage->attributes[i],16)) return NO;
        unsigned nf=(stage->attributes[i][3]>>12)&7;
        unsigned actual=nf==4 ? 2 : nf==5 ? 1 : 0;
        if (classes && classes[stage->mapped ? i : i*12+4]!=actual) stage->incompatible=1;
    }
    if (stage->mapped) return YES;
    memcpy(stage->descriptors,ud,64);
    if (words>16 && !g3Read(g3Address(ud+extended),stage->descriptors+16,(words-16)*4)) return NO;
    for (unsigned i=0;i<words;i+=4) {
        uint32_t desc[4];
        memcpy(desc,descriptors+i*4,16);
        if (!(desc[0]|desc[1]|desc[2]|desc[3])) continue;
        if (desc[3]>>31) {
            if (stage->images>=12 || i+8>words) return NO;
            stage->imageAt[stage->images++]=i;
            i+=4;
        } else if (desc[0]==1 && desc[3]) {
            if (stage->buffers>=12) return NO;
            stage->bufferAt[stage->buffers++]=i;
        } else {
            if (stage->samplers>=12) return NO;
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

// A Metal 4 argument table only stores GPU addresses. Suballocate
// aligned ranges and keep the underlying buffers resident through feedback.
typedef struct {
    MTLGPUAddress gpuAddress;
    void *contents;
    NSUInteger length;
} G3Range;

- (G3Range)snapshot:(uintptr_t)address bytes:(NSUInteger)bytes
             objects:(NSMutableArray *)objects set:(id<MTLResidencySet>)set {
    if (!bytes || bytes>32u*1024*1024) return (G3Range){0};
    NSUInteger length=(bytes+255)&~255ul;
    if (!_upload || length>_upload.length-_offset) {
        _upload=[_device newBufferWithLength:MAX(length,4u*1024*1024) options:MTLResourceStorageModeShared];
        _offset=0;
    }
    if (!_upload) return (G3Range){0};
    if (!_offset || _uploadSet!=set) {
        _uploadSet=set;
        [objects addObject:_upload];
        [set addAllocation:_upload];
    }
    G3Range view={_upload.gpuAddress+_offset,(uint8_t *)_upload.contents+_offset,length};
    _offset+=length;
    if (address && !g3Read(address,view.contents,bytes)) return (G3Range){0};
    if (!address) memset(view.contents,0,length);
    else if (length>bytes) memset((uint8_t *)view.contents+bytes,0,length-bytes);
    return view;
}

- (BOOL)bindStage:(G3Stage *)stage bindings:(NSArray<id<MTLBinding>> *)bindings
            table:(id<MTL4ArgumentTable>)table objects:(NSMutableArray *)objects
              set:(id<MTLResidencySet>)set output:(id<MTLTexture>)base {
    G3Range aux=[self snapshot:0 bytes:1024 objects:objects set:set];
    if (!aux.contents) return NO;
    float *viewport=aux.contents;
    for (unsigned i=0;i<4;i++) viewport[i]=8192;
    // Equal physical and logical sizes give a 1:1 fragment-coordinate
    // transform. The compiled shader divides these fields directly.
    uint32_t *words=aux.contents;
    words[29]=words[30]=(uint32_t)(base.width | (base.height<<16)) ?: 0x10001;
    uint32_t *sizes=words+192;
    [table setAddress:aux.gpuAddress atIndex:0];
    [table setAddress:aux.gpuAddress+768 atIndex:25];
    G3Range buffers[12]={};
    unsigned byteCount[12]={};
    NSUInteger minLength[12]={};
    for (id<MTLBinding> binding in bindings) {
        if (![binding.name hasPrefix:@"constant_alias_"]) continue;
        unsigned i=[[binding.name substringFromIndex:15] intValue]-stage->base;
        if (i>=stage->buffers) return NO;
        minLength[i]=((id<MTLBufferBinding>)binding).bufferDataSize;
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
        const uint32_t *d=stage->descriptors+stage->bufferAt[i];
        uintptr_t address=g3Address(d);
        NSUInteger stride=(d[1]>>16)&0x3fff;
        NSUInteger size=(stride ?: 1)*d[2];
        if ((d[1]>>31) || (!!address!=!!size)) return NO;
        if (!address) { buffers[i]=aux; [table setAddress:aux.gpuAddress+256 atIndex:i+1]; continue; }
        // The compiled constant alias may be larger than this draw's
        // descriptor. Zero the tail and keep the guest bounds for SSBO reads.
        if (minLength[i]>size) {
            buffers[i]=[self snapshot:0 bytes:minLength[i] objects:objects set:set];
            if (!buffers[i].contents || !g3Read(address,buffers[i].contents,size)) return NO;
        } else buffers[i]=[self snapshot:address bytes:size objects:objects set:set];
        if (!buffers[i].contents) return NO;
        byteCount[i]=size;
        sizes[1+i]=size;
        [table setAddress:buffers[i].gpuAddress atIndex:i+1];
    }
    for (id<MTLBinding> binding in bindings) {
        if (!binding.isUsed) continue;
        NSUInteger index=binding.index;
        if (binding.type==MTLBindingTypeTexture && index<stage->images && binding.access==MTLBindingAccessReadOnly) {
            const uint32_t *t=stage->descriptors+stage->imageAt[index];
            id<MTLTexture> texture=[self material:t];
            if (base && (texture.parentTexture ?: texture)==base) {
                texture=[self readableCopy:texture];
                if ((t[3]&4095)==0xf2e) texture=g3BGR(texture,texture.pixelFormat);
            }
            if (!texture || texture.textureType!=((id<MTLTextureBinding>)binding).textureType) {
                NSLog(@"Unsupported image %lu (%x %x %x %x)",index,t[0],t[1],t[2],t[3]);
                return NO;
            }
            [objects addObject:texture];
            [set addAllocation:texture.parentTexture ?: texture];
            [table setTexture:texture.gpuResourceID atIndex:index];
            words[32+stage->buffers+stage->base+index]=texture.width|(texture.height<<16);
            continue;
        }
        if (binding.type==MTLBindingTypeSampler && index<stage->samplers) {
            id<MTLSamplerState> sampler=[self materialSampler:stage->descriptors+stage->samplerAt[index]];
            if (!sampler) return NO;
            [objects addObject:sampler];
            [table setSamplerState:sampler.gpuResourceID atIndex:index];
            continue;
        }
        // SPIRV-Cross coalesces multiple typed reads into a const device
        // void* alias. Reflection loses constness for that pointer type.
        if (binding.type==MTLBindingTypeBuffer && stage->mapped && index && index<=stage->buffers &&
            [binding.name hasPrefix:@"spvBufferAliasSet0Binding"]) continue;
        if (binding.type!=MTLBindingTypeBuffer || binding.access!=MTLBindingAccessReadOnly) {
            NSLog(@"Unsupported geometry resource %@",binding);
            return NO;
        }
        if (index==0 || index==25 || index>=16) continue;
        if ([binding.name hasPrefix:@"constant_alias_"]) {
            unsigned i=[[binding.name substringFromIndex:15] intValue]-stage->base;
            if (i>=stage->buffers || ((id<MTLBufferBinding>)binding).bufferDataSize>buffers[i].length) return NO;
            [table setAddress:buffers[i].gpuAddress atIndex:index];
        } else if ([binding.name hasPrefix:@"ssbo_"]) {
            unsigned i=[[binding.name substringFromIndex:5] intValue]-stage->base-1;
            if (i>=stage->buffers) return NO;
            [table setAddress:buffers[i].gpuAddress atIndex:index];
            sizes[index]=byteCount[i];
        } else if (index>stage->buffers) {
            NSLog(@"Missing binding %@ (%lu) with %u buffers",binding.name,index,stage->buffers);
            return NO;
        }
    }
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

- (BOOL)finishGeometry:(NSError **)error {
    G3Pass *batch=_pass;
    if (!batch) return YES;
    _pass=nil;
    [batch.encoder endEncoding];
    [batch.set commit];
    [batch.commands endCommandBuffer];
    if (batch.visibility) {
        if (!_queries) _queries=[NSMutableArray array];
        [_queries addObject:batch];
    }
    return [self enqueue:batch.commands retaining:batch.objects error:error];
}

static BOOL g3ReadsOutput(G3Stage *stage,uintptr_t output) {
    for (unsigned i=0;i<stage->images;i++) {
        const uint32_t *t=stage->descriptors+stage->imageAt[i];
        if ((((uintptr_t)t[0]|((uintptr_t)(t[1]&63)<<32))<<8)==output) return YES;
    }
    return NO;
}

- (BOOL)geometry:(const G3Draw *)draw slot:(unsigned)slot error:(NSError **)error {
    const uint32_t *c=draw->context;
    NSString *vs=[NSString stringWithFormat:@"g3_%016llx_0",draw->vs];
    NSString *ps=[NSString stringWithFormat:@"g3_%016llx_0",draw->ps];
    G3Stage vertex={0},fragment={0};
    if (!g3Layout(_recipes[vs],draw->vs,draw->shader+0x4c,&vertex) ||
        !g3Layout(_recipes[ps],draw->ps,draw->shader+0xc,&fragment)) {
        NSLog(@"Missing geometry layout %@ %@ (%lu recipes)",vs,ps,(unsigned long)_recipes.count);
        return NO;
    }
    NSString *vertexProgram=vs;
    if (vertex.incompatible) {
        for (unsigned k=0;k<32;k++) {
            NSString *variant=[NSString stringWithFormat:@"g3_%016llx_%u",draw->vs,k];
            if (!_recipes[variant]) continue;
            G3Stage candidate={0};
            if (!g3Layout(_recipes[variant],draw->vs,draw->shader+0x4c,&candidate) || candidate.incompatible) continue;
            vertex=candidate;
            vertexProgram=variant;
            break;
        }
        if (vertex.incompatible) return NO;
    }
    float vp[6];
    memcpy(vp,c+0x10f,sizeof(vp));
    BOOL symmetric=!(c[0x204]&(1u<<19));
    NSString *clip=[@"clip_" stringByAppendingString:vertexProgram];
    BOOL adjusted=[_supplementNames containsObject:clip];
    if (!adjusted && (symmetric || vp[2]>0 || vp[0]<0)) {
        NSLog(@"No clip-space conversion for %@", vertexProgram);
        return NO;
    }
    vertexProgram=adjusted ? clip : (_variants[vertexProgram] ?: vertexProgram);
    unsigned mask=c[0x8e]&c[0x8f];
    unsigned control=c[0x200];
    BOOL color=(mask&15)!=0, stencil=(control&1)!=0;
    if ((mask&~255u) || (draw->format!=0x28828 && draw->format!=0x28e28)) return NO;
    id<MTLTexture> base=nil, target=nil;
    MTLPixelFormat format=MTLPixelFormatInvalid;
    if (color) {
        base=slot<16 ? _targets[slot] : _surfaces[@(draw->address)];
        if (slot==16 && base && !draw->index_address && draw->index_count==3 &&
            c[0x31e]==(draw->width|(draw->height<<16)) && !(c[0x1e0]&(1u<<30)) &&
            (base.width!=draw->width || base.height!=draw->height)) base=nil;
        if ((!base || base.sampleCount!=draw->color_samples || base.width<draw->width ||
             base.height<draw->height) && slot==16 && !(c[0x1e0]&(1u<<30))) base=[self surface:draw];
        if (!base || base.sampleCount!=draw->color_samples || base.width<draw->width || base.height<draw->height) return NO;
        format=draw->format==0x28828 ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatBGRA8Unorm_sRGB;
        target=base.pixelFormat==format ? base : [base newTextureViewWithPixelFormat:format];
        if (!target) return NO;
    }
    id<MTLTexture> second=nil;
    if (mask&0xf0) {
        uintptr_t address=(uintptr_t)c[0x327]<<8;
        [_resolved removeObjectForKey:@(address)];
        id<MTLTexture> other=_surfaces[@(address)];
        if (!other || other.width!=target.width || other.height!=target.height || other.sampleCount!=target.sampleCount ||
            (c[0x32b]!=0x28828 && c[0x32b]!=0x28e28)) return NO;
        MTLPixelFormat pf=c[0x32b]==0x28828 ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatBGRA8Unorm_sRGB;
        second=pf==other.pixelFormat ? other : [other newTextureViewWithPixelFormat:pf];
        if (!second) return NO;
    }
    id<MTLTexture> depth=nil;
    id<MTLDepthStencilState> depthState=nil;
    if (control&3) {
        depth=_surfaces[@((uintptr_t)c[0x14]<<8)];
        if (!depth || depth.pixelFormat!=MTLPixelFormatDepth32Float_Stencil8 ||
            depth.width<draw->width || depth.height<draw->height ||
            (color && (depth.width!=target.width || depth.height!=target.height || depth.sampleCount!=target.sampleCount))) return NO;
        uint32_t bits[]={control,stencil ? c[0x10b] : 0,stencil ? c[0x10c] : 0,stencil ? c[0x10d] : 0};
        NSData *key=[NSData dataWithBytes:bits length:sizeof(bits)];
        depthState=_depthStates[key];
        if (!depthState) {
            MTLDepthStencilDescriptor *d=[MTLDepthStencilDescriptor new];
            d.depthCompareFunction=control&2 ? (control>>4)&7 : MTLCompareFunctionAlways;
            d.depthWriteEnabled=(control&6)==6;
            if (stencil) {
                d.frontFaceStencil=g3Stencil(c[0x10b],(control>>8)&7,c[0x10c]);
                d.backFaceStencil=control&128 ? g3Stencil(c[0x10b]>>12,(control>>20)&7,c[0x10d]) : d.frontFaceStencil;
                if (!d.frontFaceStencil || !d.backFaceStencil) return NO;
            }
            depthState=[_device newDepthStencilStateWithDescriptor:d];
            if (!depthState) return NO;
            _depthStates[key]=depthState;
        }
    }
    if (!color && !depth) return NO;
    NSUInteger samples=color ? target.sampleCount : depth.sampleCount;
    id<MTLTexture> secondary=second.parentTexture ?: second;
    BOOL feedback=color && (g3ReadsOutput(&fragment,draw->address) || g3ReadsOutput(&vertex,draw->address));
    if (_pass && (_pass.base!=base || _pass.secondary!=secondary || _pass.depth!=depth ||
                  _pass.format!=format || _pass.format2!=second.pixelFormat || _pass.stencil!=stencil ||
                  _pass.draws>=192 || (!!draw->samples_passed!=!!_pass.visibility) || feedback)) {
        if (![self finishGeometry:error]) return NO;
    }
    G3Pass *batch=_pass;
    if (!batch) {
        batch=[G3Pass new];
        batch.objects=[NSMutableArray array];
        batch.set=[_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
        batch.base=base;
        batch.secondary=secondary;
        batch.depth=depth;
        batch.format=format;
        batch.format2=second.pixelFormat;
        batch.stencil=stencil;
    }
    NSMutableArray *objects=batch.objects;
    id<MTLResidencySet> set=batch.set;
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=29;
    layout.maxTextureBindCount=12;
    layout.maxSamplerStateBindCount=12;
    id<MTL4ArgumentTable> v=[_device newArgumentTableWithDescriptor:layout error:error];
    id<MTL4ArgumentTable> f=[_device newArgumentTableWithDescriptor:layout error:error];
    if (!v || !f || !set) return NO;
    if (adjusted) {
        G3Range transform=[self snapshot:0 bytes:16 objects:objects set:set];
        if (!transform.contents) return NO;
        float value[]={vp[0]<0 ? -1 : 1, vp[2]>0 ? -1 : 1, symmetric ? 0.5f : 1, symmetric ? 0.5f : 0};
        memcpy(transform.contents,value,sizeof(value));
        [v setAddress:transform.gpuAddress atIndex:28];
    }
    NSUInteger length=draw->index_count*draw->index_size;
    G3Range ib=draw->index_address ? [self snapshot:draw->index_address bytes:length objects:objects set:set] : (G3Range){0};
    if (draw->index_address && !ib.contents) return NO;
    unsigned maxIndex=ib.contents ? 0 : draw->index_count-1;
    for (unsigned i=0;ib.contents && i<draw->index_count;i++) {
        unsigned index=draw->index_size==2 ? ((uint16_t *)ib.contents)[i] : ((uint32_t *)ib.contents)[i];
        if (index>maxIndex) maxIndex=index;
    }
    if (maxIndex>=0x100000) return NO;
    MTLVertexDescriptor *desc=[MTLVertexDescriptor new];
    NSMutableString *key=[NSMutableString stringWithFormat:@"indexed/%@/%@/%lu/%x/%x",vertexProgram,ps,
                                 (unsigned long)format,c[0x1e0],c[0x8e]&c[0x8f]];
    [key appendFormat:@"/samples%lu/%lu/%x",samples,second.pixelFormat,c[0x1e1]];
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
            return NO;
        }
        unsigned binding=16+i;
        G3Range data=[self snapshot:address bytes:(maxIndex+1)*stride objects:objects set:set];
        if (!data.contents) return NO;
        [v setAddress:data.gpuAddress atIndex:binding];
        desc.attributes[i].format=type;
        desc.attributes[i].bufferIndex=binding;
        desc.layouts[binding].stride=stride;
        [key appendFormat:@"/%lu:%u",(unsigned long)type,stride];
    }
    id<MTLRenderPipelineState> pipeline=_pipelines[key];
    if (!pipeline) {
        MTL4RenderPipelineDescriptor *state=[MTL4RenderPipelineDescriptor new];
        state.vertexFunctionDescriptor=function([_supplementNames containsObject:vertexProgram] ? _supplement : _guest,vertexProgram);
        state.fragmentFunctionDescriptor=function([_supplementNames containsObject:ps] ? _supplement : _guest,_variants[ps] ?: ps);
        state.vertexDescriptor=desc;
        state.inputPrimitiveTopology=MTLPrimitiveTopologyClassTriangle;
        state.rasterSampleCount=samples;
        state.colorAttachments[0].pixelFormat=format;
        if (color && !g3Blend(state.colorAttachments[0],c[0x1e0],c[0x8e]&c[0x8f])) return NO;
        if (second) {
            state.colorAttachments[1].pixelFormat=second.pixelFormat;
            if (!g3Blend(state.colorAttachments[1],c[0x1e1],mask>>4)) return NO;
        }
        MTL4PipelineOptions *options=[MTL4PipelineOptions new];
        options.shaderReflection=MTL4ShaderReflectionBindingInfo;
        state.options=options;
        pipeline=[_compiler newRenderPipelineStateWithDescriptor:state compilerTaskOptions:nil error:error];
        if (!pipeline) return NO;

        _pipelines[key]=pipeline;
    }
    if (![self bindStage:&vertex bindings:pipeline.reflection.vertexBindings table:v objects:objects set:set output:base] ||
        ![self bindStage:&fragment bindings:pipeline.reflection.fragmentBindings table:f objects:objects set:set output:base]) return NO;
    [objects addObjectsFromArray:@[v,f,pipeline]];
    if (depthState) [objects addObject:depthState];
    if (!batch.encoder) {
        id<MTL4CommandAllocator> allocator=_drawAllocator;
        id<MTL4CommandBuffer> commands=[_device newCommandBuffer];
        if (!allocator || !commands) return NO;
        [objects addObjectsFromArray:@[set,allocator,commands]];
        if (base) {
            [objects addObjectsFromArray:@[base,target]];
            [set addAllocation:base];
        }
        MTL4RenderPassDescriptor *pass=[MTL4RenderPassDescriptor new];
        if (draw->samples_passed) {
            id<MTLBuffer> visibility=[_device newBufferWithLength:192*8 options:MTLResourceStorageModeShared];
            batch.visibility=visibility;
            if (visibility) {
                [objects addObject:visibility];
                [set addAllocation:visibility];
            }
            if (!visibility) return NO;
            pass.visibilityResultBuffer=visibility;
        }
        pass.colorAttachments[0].texture=target;
        pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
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
            if (stencil) {
                pass.stencilAttachment.texture=depth;
                pass.stencilAttachment.loadAction=MTLLoadActionLoad;
                pass.stencilAttachment.storeAction=MTLStoreActionStore;
            }
            pass.depthAttachment.texture=depth;
            pass.depthAttachment.loadAction=MTLLoadActionLoad;
            pass.depthAttachment.storeAction=MTLStoreActionStore;
        }
        [commands beginCommandBufferWithAllocator:allocator];
        [commands useResidencySet:set];
        id<MTL4RenderCommandEncoder> encoder=[commands renderCommandEncoderWithDescriptor:pass];
        if (!encoder) { [commands endCommandBuffer]; return NO; }
        ordered(encoder);
        batch.commands=commands;
        batch.encoder=encoder;
        _pass=batch;
    }
    id<MTL4RenderCommandEncoder> encoder=batch.encoder;
    [encoder setRenderPipelineState:pipeline];
    [encoder setArgumentTable:v atStages:MTLRenderStageVertex];
    [encoder setArgumentTable:f atStages:MTLRenderStageFragment];
    if (depth) [encoder setDepthStencilState:depthState];
    if (stencil) [encoder setStencilFrontReferenceValue:c[0x10c]&255 backReferenceValue:c[0x10d]&255];
    if (draw->samples_passed) {
        batch->counters[batch.draws]=draw->samples_passed;
        [encoder setVisibilityResultMode:MTLVisibilityResultModeCounting offset:batch.draws*8];
    }
    float blend[4];
    memcpy(blend,c+0x105,sizeof(blend));
    [encoder setBlendColorRed:blend[0] green:blend[1] blue:blend[2] alpha:blend[3]];
    double near=vp[5]-(symmetric ? vp[4] : 0), far=vp[5]+vp[4];
    [encoder setDepthClipMode:(c[0x204]&(3u<<26)) ? MTLDepthClipModeClamp : MTLDepthClipModeClip];
    [encoder setViewport:(MTLViewport){vp[1]-fabs(vp[0]),vp[3]-fabs(vp[2]),2*fabs(vp[0]),2*fabs(vp[2]),near,far}];
    BOOL clockwise=!!(c[0x205]&4);
    [encoder setFrontFacingWinding:clockwise ? MTLWindingClockwise : MTLWindingCounterClockwise];
    [encoder setCullMode:c[0x205]&1 ? MTLCullModeFront : c[0x205]&2 ? MTLCullModeBack : MTLCullModeNone];
    unsigned x=c[0xc]&0x7fff,y=(c[0xc]>>16)&0x7fff;
    [encoder setScissorRect:(MTLScissorRect){x,y,draw->width-x,draw->height-y}];
    MTLPrimitiveType primitive=draw->strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
    if (ib.contents) [encoder drawIndexedPrimitives:primitive indexCount:draw->index_count
            indexType:draw->index_size==2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
            indexBuffer:ib.gpuAddress indexBufferLength:length instanceCount:draw->instances];
    else [encoder drawPrimitives:primitive vertexStart:0 vertexCount:draw->index_count instanceCount:draw->instances];
    batch.draws++;
    if (feedback && ![self finishGeometry:error]) return NO;
    if (color && slot<16) {
        _texturedSlots|=1u<<slot;
        _renderedSlots|=1u<<slot;
    }
    return YES;
}

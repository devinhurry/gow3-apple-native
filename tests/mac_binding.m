// SPDX-License-Identifier: GPL-2.0-or-later
// Real Metal 4 pipeline reflection; fake guest memory and binding destinations.
// BindingStage.inc and BindingMethod.inc are extracted from
// Geometry.inc by test_mac_binding.py so the production methods are tested.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "MetalReplay.h"
#import "SceneTexture.h"
#import "TextureCapture.h"
#include "UniformSnapshot.h"
#include "PrePlayGraphics.h"
#include "LiveShader.h"
#include <string.h>
#include "PerfPhases.h"
#include "BindingStage.inc"
#include "VertexInput.h"
#include "DrawPsoKey.h"
#include "PsoResident.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

static struct { unsigned line, kind, index; int expected, actual; } g3IndexedDiagnostic;
static void g3RenderLog(const char *format,...) { (void)format; }
static uint64_t generation=2;
uint64_t runtime_memory_metal_generation(void) { return generation; }
static uint8_t guestA[32], guestB[32], guestC[32];
static uint8_t guestWide[65536];
static uint64_t bound[2][32];
static unsigned addressWrites[32];
static unsigned imageCalls, samplerCalls, imageSlots, samplerSlots;
static __unsafe_unretained id<MTL4ArgumentTable> g_vt;
void g3TextureProbeBytes(G3TextureDrawProbe *probe,const void *data,size_t size) {
    (void)probe; (void)data; (void)size; abort(); // regular binding must not execute the diagnostic
}

static BOOL g3Read(uintptr_t address,void *out,size_t length) {
    if (address==0x80000 && length<=sizeof(guestWide)) {
        memcpy(out,guestWide,length);
        return YES;
    }
    const uintptr_t bases[]={0x1000,0x2000,0x3000};
    const uint8_t *data[]={guestA,guestB,guestC};
    for (unsigned i=0;i<3;i++) {
        if (address>=bases[i] && length<=sizeof(guestA) && address-bases[i]<=sizeof(guestA)-length) {
            memcpy(out,data[i]+address-bases[i],length);
            return YES;
        }
    }
    return NO;
}
int runtime_memory_metal_matches(uintptr_t address,const void *expected,uint64_t size) {
    if (address==0x80000) return size<=sizeof(guestWide) && !memcmp(expected,guestWide,size);
    uint8_t bytes[32];
    return size<=sizeof(bytes) && g3Read(address,bytes,size) && !memcmp(expected,bytes,size);
}
static void enc_r_args(id<MTL4RenderCommandEncoder> encoder,MTLRenderStages stage,
                       MTLGPUAddress address,NSUInteger index) {
    (void)encoder;
    if (index<32) ++addressWrites[index];
    if (index<32) bound[stage==MTLRenderStageVertex ? 0 : 1][index]=address;
}
static BOOL reuseBinding;
static BOOL g3TableImage(id<MTL4ArgumentTable> table,NSUInteger index,MTLResourceID resource,BOOL sampler,id owner) {
    (void)owner;
    (void)table; (void)index; (void)resource;
    if (reuseBinding) return NO;
    if (sampler) { samplerCalls++; samplerSlots|=1u<<index; }
    else { imageCalls++; imageSlots|=1u<<index; }
    return YES;
}
static id<MTLTexture> g3BGR(id<MTLTexture> texture,MTLPixelFormat format) {
    (void)format;
    return texture;
}

#include "GeometryPass.inc"

@interface ResidencySpy : NSObject
@property(nonatomic,strong) NSMutableArray *allocations;
- (void)addAllocation:(id)allocation;
@end
@implementation ResidencySpy
- (instancetype)init {
    if ((self=[super init])) _allocations=[NSMutableArray array];
    return self;
}
- (void)addAllocation:(id)allocation { [_allocations addObject:allocation]; }
@end

#import "MaterialGroup.h"
#import "PsoPriority.h"

static int checkArchivedTasks(void) {
    NSArray *draw=@[@"same-label",@[@[@1,@"vertex"],@[@0,@"fragment"]]];
    NSArray *other=@[draw,@"other"];
    NSSet *keys=[NSSet setWithObject:@"combat"];
    CHECK(g3WarmArchivedTask(other,127,keys));
    CHECK(!g3WarmArchivedTask(other,128,keys));
    CHECK(g3WarmArchivedTask(@[draw,@"combat"],128,keys));
    CHECK(g3WarmArchivedTask(@[draw,@"combat"],400,keys));
    NSArray *live=@[@"live",@[@[@1,@"vertex"],@[@2,@"runtime"]]];
    NSArray *compute=@[@"kernel",@[@0,@[@3,@"offline"]],@"C"];
    CHECK(g3WarmArchivedTask(@[live,@"live"],128,keys));
    CHECK(g3WarmArchivedTask(@[compute,@"compute"],128,keys));
    return 0;
}

static int checkHeroState(void) {
    NSCountedSet *group=[NSCountedSet set];
    [group addObject:@"plain"];
    [group addObject:@"plain"];
    CHECK(!g3MixedSamplerLibrary(group));
    [group addObject:@"mixed"];
    CHECK([g3MixedSamplerLibrary(group) isEqual:@"mixed"]);
    [group addObject:@"extra"];
    CHECK(!g3MixedSamplerLibrary(group));
    CHECK(!g3CombatOwner(0) && !g3CombatOwner(1));
    const G3CombatMaterial *linked=NULL;
    for (unsigned i=0;i<G3CombatMaterialCount;i++) {
        const G3CombatMaterial *m=&g3CombatMaterials[i];
        CHECK(g3CombatOwner(m->owner)==m->owner);
        if (m->alias) CHECK(g3CombatOwner(m->alias)==m->owner);
        if (!m->vertex) { linked=m; continue; }
        NSArray *recipe=g3CombatSamplerRecipe(m,nil,@"fragment");
        NSArray *state=recipe[1];
        CHECK([state[0][0] isEqual:@1] && [state[0][1] hasPrefix:@"clip_g3_"]);
        CHECK([state[1] isEqual:(@[@3,@"fragment"])]);
        CHECK([state[3][0] isEqual:(@[@81,@0,@1,@0,@0,@1,@0,@0,@15])]);
        CHECK([state[4][5][0] unsignedIntValue]==(m->stride==40 ? 18 : 31));
        CHECK([state[5][16][0] unsignedIntValue]==m->stride);
        CHECK([state[5][17][0] unsignedIntValue]==m->uvStride);
    }
    CHECK(linked);
    NSArray *mixed=g3CombatSamplerRecipe(linked,@"vertex",@"fragment");
    CHECK([mixed[0] isEqual:@"indexed/g3_live/g3_live"]);
    NSArray *desc=mixed[1];
    CHECK([desc[0] isEqual:(@[@3,@"vertex"])] && [desc[1] isEqual:(@[@3,@"fragment"])]);
    CHECK([desc[2] isEqual:(@[@2,@0,@0,@1,@1,@3,@0,@0,@1,@3,@0,@1])]);
    CHECK([desc[3][0] isEqual:(@[@81,@1,@11,@14,@0,@1,@0,@3,@15])]);
    for (unsigned i=1;i<8;i++) CHECK([desc[3][i] isEqual:(@[@0,@0,@1,@0,@0,@1,@0,@0,@15])]);
    const unsigned format[6]={30,29,24,24,9,18};
    for (unsigned i=0;i<6;i++) {
        CHECK([desc[4][i] isEqual:(@[@(format[i]),@0,@(16+i)])]);
        CHECK([desc[5][16+i] isEqual:(@[@(i==1 ? 16 : 40),@1,@1])]);
    }
    CHECK([desc[4][6] isEqual:(@[@0,@0,@0])]);
    CHECK(g3HeroRecipes(nil).count==0);
    CHECK(g3HeroRecipes(@[@"only"]).count==0);
    CHECK(g3HeroRecipes((@[@"a",@"b",@"c"])).count==0);
    NSArray *digests=@[@"a",@"b"];
    NSArray *rows=g3HeroRecipes(digests);
    CHECK(rows.count==4);
    for (unsigned i=0;i<4;i++) {
        unsigned variant=i/2;
        NSString *vs=[NSString stringWithFormat:@"clip_g3_3e8ae3f5a3a4414c_%u",variant];
        NSArray *state=rows[i][1];
        CHECK([state[0] isEqual:(@[@1,vs])] && [state[1] isEqual:(@[@3,digests[i%2]])]);
        CHECK([state[2] isEqual:(@[@2,@0,@0,@1,@1,@3,@0,@0,@1,@3,@0,@1])]);
        CHECK([state[3][0] isEqual:(@[@81,@0,@1,@0,@0,@1,@0,@0,@15])]);
        NSArray *attributes=state[4], *layouts=state[5];
        CHECK(attributes.count==31 && layouts.count==31);
        CHECK([attributes[4] isEqual:(@[@(variant ? 31 : 30),@0,@20])]);
        CHECK([layouts[17] isEqual:(@[@(variant ? 8 : 20),@1,@1])]);
        CHECK([layouts[20] isEqual:(@[@(variant ? 40 : 20),@1,@1])]);
    }
    return 0;
}

static int checkSharedCombatState(void) {
    NSArray *vs=@[@1,@"clip_g3_c4e5d7b8f47d0810_0"], *ps=@[@0,@"g3_c4e5d7b83a0ef05d_1"];
    NSArray *misc=@[@1,@0,@0,@1,@1,@3,@0,@0,@1,@1,@0,@1];
    NSArray *color=@[@80,@1,@4,@5,@0,@0,@1,@0,@15];
    NSMutableArray *colors=[NSMutableArray arrayWithObject:color];
    while (colors.count<8) [colors addObject:@[@0,@0,@1,@0,@0,@1,@0,@0,@15]];
    NSMutableArray *attrs=[NSMutableArray array], *layouts=[NSMutableArray array];
    NSArray *formats=@[@29,@30,@29,@29,@30,@31,@31];
    for (unsigned i=0;i<31;i++) {
        [attrs addObject:i<formats.count ? @[formats[i],@0,@(16+i)] : @[@0,@0,@0]];
        [layouts addObject:@[@0,@1,@1]];
    }
    for (unsigned i=0;i<formats.count;i++) layouts[16+i]=@[@48,@1,@1];
    NSString *key=@"indexed/clip_g3_c4e5d7b8f47d0810_0/g3_c4e5d7b83a0ef05d_0";
    NSArray *state=@[vs,ps,misc,colors,attrs,layouts];
    NSArray *variants=g3CombatSharedStateRecipes(@[key,state]);
    const NSUInteger count=TARGET_OS_OSX ? 14 : 13;
    CHECK(variants.count==count && state[0]==vs && state[1]==ps);
    NSString *tsv=[NSString stringWithContentsOfFile:@"packaging/ios/pso_manifest.tsv"
                                            encoding:NSUTF8StringEncoding error:NULL];
    NSMutableSet *captures=[NSMutableSet set];
    for (NSString *line in [tsv componentsSeparatedByString:@"\n"]) if ([line hasPrefix:@"R\t"]) {
        NSData *data=[[line substringFromIndex:2] dataUsingEncoding:NSUTF8StringEncoding];
        NSArray *record=[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
        CHECK(record.count==2);
        [captures addObject:record[1]];
    }
    CHECK([captures containsObject:state]);
    NSMutableSet *keys=[NSMutableSet set];
    for (NSArray *row in variants) {
        NSArray *result=row[1], *vertex=result[0], *fragment=result[1];
        CHECK([captures containsObject:result]);
        CHECK([row[0] isEqual:([NSString stringWithFormat:@"indexed/%@/%@",vertex[1],fragment[1]])]);
        if (keys.count<3) for (unsigned i=2;i<6;i++) CHECK(result[i]==state[i]);
        CHECK(!g3CombatSharedStateRecipes(row));
        [keys addObject:row[0]];
    }
    CHECK(keys.count==count && [keys containsObject:@"indexed/clip_g3_1dc8afeb6eadd7fc_0/g3_1dc8afebc52c1356_0"]);
#if TARGET_OS_OSX
    CHECK([keys containsObject:@"indexed/clip_g3_30e354c9bbe4f109_0/g3_30e354c9fa8dbe71_1"]);
#endif
    CHECK([keys containsObject:@"indexed/clip_g3_c917cddb4a6cdfe7_0/g3_c917cddb861c665f_0"]);
    CHECK([keys containsObject:@"indexed/clip_g3_429f26364ee8cbbf_0/g3_429f2636f0f92e7f_1"]);
    NSArray *wrong=@[@0,@"g3_c4e5d7b83a0ef05d_0"];
    CHECK(!g3CombatSharedStateRecipes((@[key,@[vs,wrong,misc,colors,attrs,layouts]])));
    CHECK(!g3CombatSharedStateRecipes((@[@"compute",state])));
    CHECK(!g3CombatSharedStateRecipes((@[key,@[ps,vs,misc,colors,attrs,layouts]])));
    colors[1]=color;
    CHECK(!g3CombatSharedStateRecipes((@[key,state])));
    colors[1]=colors[2];
    attrs[7]=@[@29,@0,@23];
    CHECK(!g3CombatSharedStateRecipes((@[key,state])));
    attrs[7]=@[@0,@0,@0];
    layouts[22]=@[@32,@1,@1];
    CHECK(!g3CombatSharedStateRecipes((@[key,state])));
    return 0;
}

static int checkCombatBlend(void) {
    NSArray *misc=@[@2,@0,@0,@1,@1,@3,@0,@0,@1,@3,@0,@1];
    NSArray *opaque=@[@81,@0,@1,@0,@0,@1,@0,@0,@15];
    NSArray *expected=@[@81,@1,@11,@14,@0,@1,@0,@3,@15];
    NSArray *other=@[@0,@0,@1,@0,@0,@1,@0,@0,@15];
    NSArray *names=@[@"clip_g3_3ea8243d8634f5c0_0", @"clip_g3_ae6d8bae8634f5c0_0",
                     @"clip_g3_ae6d8bae8634f5c0_1", @"clip_g3_a43ce4308634f5c0_0"];
    for (NSString *name in names) {
        NSArray *vs=@[@1,name];
        NSArray *ps=[name isEqual:names.firstObject] ? @[@0,@"g3_3ea8243dc299f63d_0"] : @[@2,@"g3_live_test"];
        NSString *key=[NSString stringWithFormat:@"indexed/%@/%@",name,ps[1]];
        NSArray *state=@[vs,ps,misc,@[opaque,other],@[],@[]];
        NSArray *row=@[key,state];
        NSArray *blend=g3CombatBlendRecipe(row);
        CHECK([blend isEqual:(@[key,@[vs,ps,misc,@[expected,other],@[],@[]]])]);
        CHECK([state[3][0] isEqual:opaque] && !g3CombatBlendRecipe(blend));
        NSMutableArray *different=[state mutableCopy];
        different[0]=@[@1,@"clip_g3_0000000000000000_0"];
        CHECK(!g3CombatBlendRecipe(@[key,different]));
        different[0]=vs;
        different[1]=@[@0,@"g3_other"];
        CHECK(!g3CombatBlendRecipe(@[key,different]));
        different[1]=ps;
        different[3]=@[@[@80,@0,@1,@0,@0,@1,@0,@0,@15],other];
        CHECK(!g3CombatBlendRecipe(@[key,different]));
    }
    return 0;
}

// These tests exercise regular bindings with optional capture off.
// A diagnostic lookup or report on this path is a test failure.
_Atomic bool g3TraceActive=false;
unsigned gow3_ios_slot(uintptr_t address) { (void)address; abort(); }
#define G3_SURFACE_GET(address) ((id<MTLTexture>)nil)
void g3TraceBindingFailure(const uint32_t *t,BOOL fragment,NSUInteger slot,NSInteger expected,NSInteger actual,
                           id<MTLTexture> surface,BOOL rejectedOwner) {
    (void)t; (void)fragment; (void)slot; (void)expected; (void)actual;
    (void)surface; (void)rejectedOwner;
    abort();
}
@interface BindingScreen : NSObject {
    G3TextureCapture *_textureCapture;
    BOOL _traceRejectedColor;
    id<MTLTexture> _targets[16];
    G3MaterialGroups *_materialGroups;
    G3Pass *_pass;
    G3Range _cached[2];
    G3Uniforms _uniform;
    BOOL _useUniformSnapshots;
}
@property(nonatomic,strong) NSMutableArray *snapshots;
@property(nonatomic,strong) id<MTLTexture> image, feedbackCopy;
@property(nonatomic,strong) id<MTLSamplerState> sampler;
@property(nonatomic) unsigned copies;
- (id<MTLTexture>)material:(const uint32_t *)descriptor multisample:(BOOL)multisample;
- (id<MTLSamplerState>)materialSampler:(const uint32_t *)descriptor;
- (id<MTLTexture>)readableCopy:(id<MTLTexture>)texture;
- (BOOL)bindStage:(G3Stage *)stage plan:(NSArray *)plan table:(id<MTL4ArgumentTable>)table
          objects:(NSMutableArray *)objects set:(id<MTLResidencySet>)set output:(id<MTLTexture>)base;
- (void)newPass;
@end
static void dropDrawEntry(void *entry) { CFRelease(entry); }
@implementation BindingScreen
- (id<MTLTexture>)groupMaterial:(NSData *)key descriptor:(const uint32_t *)t {
    (void)key; (void)t; return _image;
}
- (instancetype)init {
    if ((self=[super init])) { _snapshots=[NSMutableArray array]; _useUniformSnapshots=YES; }
    return self;
}
- (G3Range)allocate:(NSUInteger)length {
    // Poison both the payload and the alignment padding so the production
    // upload path must initialize every byte the shader can inspect.
    NSUInteger aligned=(length+255)&~255ul;
    NSMutableData *v=[NSMutableData dataWithLength:aligned];
    memset(v.mutableBytes,0xa5,aligned);
    [_snapshots addObject:v];
    return (G3Range){(uintptr_t)v.mutableBytes,v.mutableBytes,aligned};
}
- (id<MTLTexture>)material:(const uint32_t *)descriptor multisample:(BOOL)multisample { (void)descriptor; (void)multisample; return _image; }
- (id<MTLSamplerState>)materialSampler:(const uint32_t *)descriptor { (void)descriptor; return _sampler; }
- (id<MTLTexture>)readableCopy:(id<MTLTexture>)texture { (void)texture; _copies++; return _feedbackCopy; }
#define _replay self
#include "BindingMethod.inc"
#undef _replay
- (void)newPass { g3UniformBegin(&_uniform,_uniform.epoch+1); memset(_cached,0,sizeof(_cached)); }
- (BOOL)bindStage:(G3Stage *)stage plan:(NSArray *)plan table:(id<MTL4ArgumentTable>)table
          objects:(NSMutableArray *)objects set:(id<MTLResidencySet>)set output:(id<MTLTexture>)base {
    return [self bindStage:stage plan:plan disableFocus:NO table:table objects:objects set:set output:base cached:&_cached[table!=g_vt] probe:NULL];
}
@end

// Reflection metadata can also be constructed without a GPU, including
// inactive and writable bindings that a particular Metal compiler may omit.
@interface FakeBinding : NSObject
@property(nonatomic,copy) NSString *name;
@property(nonatomic) NSUInteger index, bufferDataSize;
@property(nonatomic) MTLBindingType type;
@property(nonatomic) MTLBindingAccess access;
@property(nonatomic) MTLTextureType textureType;
@property(nonatomic,getter=isUsed) BOOL used;
@end
@implementation FakeBinding
@end
@interface ReflectionSpy : NSObject
@property(nonatomic,strong) NSArray *vertexBindings, *fragmentBindings;
@end
@implementation ReflectionSpy
@end
@interface PipelineSpy : NSObject
@property(nonatomic,strong) ReflectionSpy *reflection;
@end
@implementation PipelineSpy
@end

static MTL4LibraryFunctionDescriptor *function(id<MTLLibrary> lib,NSString *name) {
    MTL4LibraryFunctionDescriptor *d=[MTL4LibraryFunctionDescriptor new];
    d.library=lib; d.name=name;
    return d;
}
static const G3BindingOp *findOp(NSArray *plan,NSString *name) {
    NSUInteger i=[plan[1] indexOfObject:name];
    if (i==NSNotFound) return NULL;
    NSData *data=plan[0];
    return ((const G3StagePlan *)data.bytes)->ops+i;
}
static id<MTLTexture> texture2D(id<MTLDevice> device) {
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                              width:4 height:4 mipmapped:NO];
    d.usage=MTLTextureUsageShaderRead;
    return [device newTextureWithDescriptor:d];
}
static void descriptor(uint32_t *d,uint32_t address) {
    d[0]=address; d[1]=4u<<16; d[2]=4; d[3]=0;
}

int main(int argc,const char *argv[]) {
    @autoreleasepool {
        if (argc!=2) return 2;
        uint8_t fetch[]={0,0,0,0,0,4,5,6,1};
        CHECK(g3InputMatches(fetch,(10u<<15)|0x3ac));
        CHECK(!g3InputMatches(fetch,(10u<<15)|0x000));
        CHECK(!g3InputMatches(fetch,(10u<<15)|(4u<<12)|0x3ac));
        CHECK(g3InputMatches(fetch,(7u<<15)|0x32e));
        fetch[0]=1;
        CHECK(!g3InputMatches(fetch,(10u<<15)|0x3ac));
        uint32_t reserved=(1u<<25)|(1u<<28);
        for (unsigned i=0;i<12;i++) {
            unsigned slot=g3VertexSlot(i);
            CHECK(slot>=16 && slot<30 && !(reserved&(1u<<slot)));
            reserved|=1u<<slot;
        }
        uint32_t ud[16]={[2]=32,[8]=99},last;
        G3DrawOffsets offsets=g3DrawOffsets(512,ud,2,8);
        CHECK(offsets.vertex==512 && offsets.instance==99);
        offsets=g3DrawOffsets(0,ud,2,-1);
        CHECK(offsets.vertex==32 && offsets.instance==0);
        uint16_t small[3]={2,8,4};
        uint32_t wide[3]={7,65536,6};
        CHECK(g3LastVertex(NULL,0,3,584,&last) && last==586);
        CHECK(g3LastVertex(small,2,3,512,&last) && last==520);
        CHECK(g3LastVertex(wide,4,3,(uint32_t)-6,&last) && last==65530);
        CHECK(!g3LastVertex(wide,4,3,(uint32_t)-7,&last));
        CHECK(!g3LastVertex(NULL,0,2,UINT32_MAX,&last));
        CHECK(!g3LastVertex(small,2,3,0xffff8,&last));
        if (@available(macOS 26.0,*)) {
            id<MTLDevice> device=MTLCreateSystemDefaultDevice();
            if (!device || ![device supportsFamily:MTLGPUFamilyMetal4]) {
                fprintf(stderr,"Metal 4 device unavailable\n"); return 77;
            }
            NSData *bytes=[NSData dataWithContentsOfFile:@(argv[1])];
            CHECK(bytes.length);
            dispatch_data_t libData=dispatch_data_create(bytes.bytes,bytes.length,nil,^{ (void)bytes; });
            NSError *error=nil;
            id<MTLLibrary> library=[device newLibraryWithData:libData error:&error];
            if (!library) fprintf(stderr,"Library: %s\n",error.localizedDescription.UTF8String);
            CHECK(library);
            id<MTL4Compiler> compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
            CHECK(compiler);
            MTL4RenderPipelineDescriptor *d=[MTL4RenderPipelineDescriptor new];
            d.vertexFunctionDescriptor=function(library,@"binding_vertex");
            d.fragmentFunctionDescriptor=function(library,@"binding_fragment");
            d.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
            d.rasterSampleCount=1;
            MTL4PipelineOptions *options=[MTL4PipelineOptions new];
            options.shaderReflection=MTL4ShaderReflectionBindingInfo | MTL4ShaderReflectionBufferTypeInfo;
            d.options=options;
            id<MTLRenderPipelineState> pipeline=[compiler newRenderPipelineStateWithDescriptor:d compilerTaskOptions:nil error:&error];
            if (!pipeline) fprintf(stderr,"Pipeline: %s\n",error.localizedDescription.UTF8String);
            CHECK(pipeline && pipeline.reflection);
            BindingScreen *screen=[BindingScreen new];
            BOOL failedFragment=NO;
            CHECK(!g3MakeDrawPipeline(pipeline,G3AuxInvalid,G3_AUX_SCENE,&failedFragment) && !failedFragment);
            CHECK(!g3MakeDrawPipeline(pipeline,G3_AUX_NONE,G3AuxInvalid,&failedFragment) && failedFragment);
            G3DrawPipeline *plans=g3MakeDrawPipeline(pipeline,G3_AUX_NONE,G3_AUX_SCENE,&failedFragment);
            CHECK(plans && plans->state==pipeline);
            NSArray *vertex=plans->vertexPlan, *fragment=plans->fragmentPlan;
            CHECK(vertex && fragment);
            const G3BindingOp *constant=findOp(vertex,@"constant_alias_3"), *ssbo=findOp(vertex,@"ssbo_5");
            const G3BindingOp *image=findOp(fragment,@"image"), *sampler=findOp(fragment,@"state");
            CHECK(constant && constant->used && constant->type==MTLBindingTypeBuffer &&
                  constant->nameKind==G3BindConstant && constant->number==3 &&
                  constant->index==4 && constant->bufferSize==16);
            CHECK(ssbo && ssbo->used && ssbo->type==MTLBindingTypeBuffer &&
                  ssbo->nameKind==G3BindSSBO && ssbo->number==5 && ssbo->index==5);
            CHECK(image && image->used && image->type==MTLBindingTypeTexture && image->index==0 &&
                  image->access==MTLBindingAccessReadOnly && image->textureType==MTLTextureType2D);
            CHECK(sampler && sampler->used && sampler->type==MTLBindingTypeSampler && sampler->index==0);
            CHECK(g3LiveAuxLayout(pipeline.reflection.vertexBindings,@"vertex",@"binding_vertex")==G3_AUX_NONE);
            CHECK(g3LiveAuxLayout(pipeline.reflection.fragmentBindings,@"fragment",@"binding_fragment")==G3AuxInvalid);
            CHECK(!g3BindingStagePlan(pipeline.reflection.fragmentBindings,G3AuxInvalid));
            NSDictionary *catalog=@{@"guest":@{@"fragment":@{@"chosen":@(G3_AUX_SCENE)}},
                                     @"supplement":@{@"fragment":@{@"chosen":@(G3_AUX_GCN)}}};
            CHECK(g3AuxLayout(catalog,NO,@"fragment",@"chosen")==G3_AUX_SCENE);
            CHECK(g3AuxLayout(catalog,YES,@"fragment",@"chosen")==G3_AUX_GCN);
            CHECK(g3AuxLayout(catalog,YES,@"vertex",@"chosen")==G3AuxInvalid);
            CHECK(g3AuxLayout(catalog,NO,@"fragment",@"alias")==G3AuxInvalid);
            puts("PASS: real Metal 4 reflection");

            NSObject *table=[NSObject new];
            g_vt=(id<MTL4ArgumentTable>)(id)table;
            ResidencySpy *residency=[ResidencySpy new];
            NSMutableArray *objects=[NSMutableArray array];
            id<MTLTexture> base=texture2D(device);
            CHECK(base);
            for (unsigned i=0;i<32;i++) { guestA[i]=(uint8_t)(i+1); guestB[i]=(uint8_t)(i+41); guestC[i]=(uint8_t)(i+81); }
            G3Stage stage={0};
            stage.base=3; stage.buffers=2; stage.bufferAt[0]=0; stage.bufferAt[1]=4;
            descriptor(stage.descriptors,0x1000); descriptor(stage.descriptors+4,0x2000);
            stage.descriptors[3]=0x20077fac;
            CHECK([screen bindStage:&stage plan:vertex table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][4] && bound[0][5]);
            CHECK(!memcmp((void *)bound[0][4],guestA,16) && !memcmp((void *)bound[0][5],guestB,16));
            stage.descriptors[0]=0x3000;
            memset(guestB,0xd3,16);
            memset(bound,0,sizeof(bound));
            [screen newPass];
            [screen.snapshots removeAllObjects];
            CHECK([screen bindStage:&stage plan:vertex table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][4] && bound[0][5]);
            CHECK(!memcmp((void *)bound[0][4],guestC,16) && !memcmp((void *)bound[0][5],guestB,16));
            CHECK(((uint32_t *)bound[0][25])[5]==16);
            uint64_t firstBlock=bound[0][0];
            CHECK(firstBlock && bound[0][25]==firstBlock+768);
            guestB[0]^=1;
            CHECK([screen bindStage:&stage plan:vertex table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][0]==firstBlock && !memcmp((void *)bound[0][5],guestB,16));
            CHECK([screen bindStage:&stage plan:vertex table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][0]==firstBlock);
            NSArray *gcnVertex=g3BindingStagePlan(pipeline.reflection.vertexBindings,G3_AUX_GCN);
            CHECK([screen bindStage:&stage plan:gcnVertex table:g_vt objects:objects set:(id)residency output:base]);
            uint64_t changedBlock=bound[0][0];
            CHECK(changedBlock!=firstBlock && ((uint32_t *)changedBlock)[14]==16);
            CHECK(((uint32_t *)firstBlock)[14]==0);
            [screen newPass];
            CHECK([screen bindStage:&stage plan:gcnVertex table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][0]!=changedBlock);
            puts("PASS: per-pass Metal argument block lifetime");
            [screen newPass];
            G3Range c1=[screen uniform:0x1000 bytes:8 need:16];
            G3Range c2=[screen uniform:0x1000 bytes:8 need:16];
            CHECK(c1.contents && c1.contents==c2.contents && ((uint64_t *)c1.contents)[1]==0);
            guestA[0]^=1;
            G3Range c3=[screen uniform:0x1000 bytes:8 need:16];
            CHECK(c3.contents!=c1.contents && !memcmp(c3.contents,guestA,8));
            CHECK(memcmp(c1.contents,guestA,8));
            G3Range c4=[screen uniform:0x1000 bytes:16 need:16];
            CHECK(c4.contents!=c3.contents && !memcmp(c4.contents,guestA,16));
            CHECK(g3UniformIndex(0x1000,16)!=g3UniformIndex(0x1010,16));
            G3Range c5=[screen uniform:0x1010 bytes:16 need:16];
            CHECK(c5.contents!=c4.contents && !memcmp(c5.contents,guestA+16,16));
            CHECK([screen uniform:0x1000 bytes:16 need:16].contents==c4.contents);
            [screen newPass];
            G3Range c6=[screen uniform:0x1010 bytes:16 need:16];
            CHECK(c6.contents!=c5.contents);
            CHECK(![screen uniform:0x1011 bytes:16 need:16].contents);
            // A wide read-only descriptor must match through its final byte.
            // A shorter alias of the same allocation needs a fresh zero tail.
            size_t wide=sizeof(guestWide);
            memset(guestWide,0x7a,wide);
            G3Range before=[screen uniform:0x80000 bytes:wide need:wide];
            CHECK(before.contents && [screen uniform:0x80000 bytes:wide need:wide].contents==before.contents);
            guestWide[wide-1]=0xeb;
            G3Range updated=[screen uniform:0x80000 bytes:wide need:wide];
            CHECK(updated.contents && updated.contents!=before.contents);
            CHECK(((uint8_t *)before.contents)[wide-1]==0x7a && !memcmp(guestWide,updated.contents,wide));
            G3Range padded=[screen uniform:0x80000 bytes:wide-1 need:wide];
            CHECK(padded.contents && padded.contents!=updated.contents && !((uint8_t *)padded.contents)[wide-1]);
            [screen newPass];
            CHECK([screen uniform:0x80000 bytes:wide-1 need:wide].contents!=padded.contents);
            puts("PASS: versioned uniform snapshots");
            puts("PASS: live guest data");

            // Inactive aliases must never reorder compiler slots. A plan
            // never observes later changes to the original reflection object.
            FakeBinding *inactive=[FakeBinding new];
            inactive.name=@"constant_alias_3"; inactive.index=4; inactive.type=MTLBindingTypeBuffer;
            inactive.access=MTLBindingAccessReadOnly; inactive.bufferDataSize=16; inactive.used=NO;
            NSArray *frozen=g3BindingStagePlan(@[(id<MTLBinding>)(id)inactive],G3_AUX_NONE);
            inactive.name=@"changed"; inactive.index=12; inactive.used=YES;
            const G3BindingOp *saved=findOp(frozen,@"constant_alias_3");
            CHECK(saved && !saved->used && saved->index==4 && saved->bufferSize==16);
            // A DoF composite and another draw can read exactly the same guest constants.
            // The composite must edit a private copy even inside one encoder.
            float focus[20]={1,2,3,4,-1,-2,-3,5,1,6};
            memcpy(guestWide,focus,sizeof(focus));
            G3Stage composite={0};
            composite.base=3; composite.buffers=1;
            descriptor(composite.descriptors,0x80000);
            composite.descriptors[2]=20;
            id<MTL4ArgumentTable> focusTable=(id)[NSObject new];
            [screen newPass];
            CHECK([screen bindStage:&composite plan:frozen table:focusTable objects:objects set:(id)residency output:base]);
            const float *original=(const float *)bound[1][1];
            CHECK(original && !memcmp(original,focus,sizeof(focus)));
            G3Range auxBlock={0};
            CHECK([screen bindStage:&composite plan:frozen disableFocus:YES table:focusTable objects:objects
                               set:(id)residency output:base cached:&auxBlock probe:NULL]);
            const float *neutral=(const float *)bound[1][1];
            CHECK(neutral && neutral!=original && neutral[0]==0 && neutral[4]==0 && neutral[8]==1);
            CHECK(!memcmp(original,focus,sizeof(focus)) && !memcmp(guestWide,focus,sizeof(focus)));
            CHECK([screen bindStage:&composite plan:frozen table:focusTable objects:objects set:(id)residency output:base]);
            CHECK((const float *)bound[1][1]==original);
            [screen newPass];
            G3Stage reordered=stage;
            reordered.descriptors[3]=0; reordered.descriptors[7]=0x20077fac;
            CHECK([screen bindStage:&reordered plan:frozen table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(reordered.bufferAt[0]==0 && reordered.bufferAt[1]==4);
            CHECK(!memcmp((void *)bound[0][1],guestC,16) && !memcmp((void *)bound[0][2],guestB,16));
            FakeBinding *secondAlias=[FakeBinding new];
            secondAlias.name=@"constant_alias_4"; secondAlias.index=5; secondAlias.type=MTLBindingTypeBuffer;
            secondAlias.bufferDataSize=48; secondAlias.used=NO;
            inactive.name=@"constant_alias_3"; inactive.used=NO;
            NSArray *multiple=g3BindingStagePlan(@[(id)secondAlias,(id)[FakeBinding new],(id)inactive],G3_AUX_NONE);
            const G3StagePlan *slots=[multiple[0] bytes];
            CHECK(slots && slots->firstConstant==0 && slots->ops[0].nextConstant==2 &&
                  slots->ops[2].nextConstant==slots->count);
            CHECK([screen bindStage:&reordered plan:multiple table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(!memcmp((void *)bound[0][2],guestB,16) && !((uint8_t *)bound[0][2])[47]);
            secondAlias.index=1;
            secondAlias.used=YES;
            secondAlias.access=MTLBindingAccessReadOnly;
            NSArray *remap=g3BindingStagePlan(@[(id)secondAlias],G3_AUX_NONE);
            memset(addressWrites,0,sizeof(addressWrites));
            CHECK([screen bindStage:&reordered plan:remap table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(addressWrites[1]==1 && bound[0][1]==bound[0][2] && !memcmp((void *)bound[0][1],guestB,16));
            uint32_t flatWords[16]={0};
            reordered.flat=flatWords;
            CHECK([screen bindStage:&reordered plan:remap table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(addressWrites[1]==2 && !memcmp((void *)bound[0][1],guestC,16));
            reordered.flat=NULL;
            reordered.base=4; // the last alias now underflows the live base
            CHECK(![screen bindStage:&reordered plan:multiple table:g_vt objects:objects set:(id)residency output:base]);
            puts("PASS: inactive alias metadata");

            FakeBinding *spv=[FakeBinding new];
            spv.name=@"spvBufferAliasSet0Binding1"; spv.index=1; spv.type=MTLBindingTypeBuffer;
            spv.access=MTLBindingAccessReadWrite; spv.used=YES;
            NSArray *spvPlan=g3BindingStagePlan(@[(id<MTLBinding>)(id)spv],G3_AUX_NONE);
            G3Stage mapped=stage; mapped.mapped=YES;
            CHECK([screen bindStage:&mapped plan:spvPlan table:g_vt objects:objects set:(id)residency output:base]);
            uint64_t writable=bound[0][1],readOnly=bound[0][2];
            CHECK(writable && readOnly);
            CHECK([screen bindStage:&mapped plan:spvPlan table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][1]!=writable && bound[0][2]==readOnly);
            generation+=2; // Same VA and bytes in a new mapping must miss.
            CHECK([screen bindStage:&mapped plan:spvPlan table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][2]!=readOnly); readOnly=bound[0][2];
            guestB[5]^=0x10;
            CHECK([screen bindStage:&mapped plan:spvPlan table:g_vt objects:objects set:(id)residency output:base]);
            CHECK(bound[0][2]!=readOnly && !memcmp((void *)bound[0][2],guestB,16));
            mapped.mapped=NO;
            CHECK(![screen bindStage:&mapped plan:spvPlan table:g_vt objects:objects set:(id)residency output:base]);
            puts("PASS: mapped buffer alias");

            // A second stage uses the same plan with new texture/sampler objects.
            id<MTLTexture> first=texture2D(device), second=texture2D(device);
            id<MTLSamplerState> s1=[device newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
            id<MTLSamplerState> s2=[device newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
            CHECK(first && second && s1 && s2);
            G3Stage fs={0}; fs.images=1; fs.samplers=1; fs.imageAt[0]=8; fs.samplerAt[0]=16;
            G3MaterialGroups groups={0};
            NSData *identity=[NSData data];
            G3MaterialGroup *group=g3MaterialGroup(&groups,identity,&fs);
            CHECK(group && !groups.hits);
            group->states[0]=s1;
            CHECK(g3MaterialGroup(&groups,identity,&fs)->states[0]==s1 && groups.hits==1);
            fs.descriptors[19]=1;
            CHECK(!g3MaterialGroup(&groups,identity,&fs)->states[0] && groups.hits==1);
            fs.descriptors[19]=0;
            fs.descriptors[15]=1;
            CHECK(!g3MaterialGroup(&groups,identity,&fs)->states[0] && groups.hits==1);
            fs.descriptors[15]=0;
            fs.images=9;
            CHECK(!g3MaterialGroup(&groups,identity,&fs));
            fs.images=1;

            CHECK(checkCombatBlend()==0);
            CHECK(checkArchivedTasks()==0);
            CHECK(checkHeroState()==0);
            CHECK(checkSharedCombatState()==0);
            NSArray *cold=@[@"cold",@[@"v1",@"a"]];
            NSArray *rare=@[@"rare",@[@"v2",@"c"]];
            NSArray *hot1=@[@"one",@[@"v1",@"a"]], *hot2=@[@"two",@[@"v1",@"b"]];
            NSMutableArray *tasks=[@[@[cold],@[rare],@[hot1],@[hot2]] mutableCopy];
            CHECK(g3RankWarmTasks(tasks,[NSSet setWithArray:(@[rare,hot1,hot2])])==4);
            CHECK([tasks isEqual:(@[@[hot1],@[hot2],@[rare],@[cold]])]);
            NSObject *fragmentTable=[NSObject new];
            screen.image=first; screen.sampler=s1;
            CHECK([screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            const uint32_t *aux=(const uint32_t *)bound[1][0];
            CHECK(aux && aux[29]==0 && aux[30]==0 && aux[31]==0x40004 && aux[32]==0x40004);
            CHECK([objects containsObject:first] && [objects containsObject:s1] && [residency.allocations containsObject:first]);
            NSUInteger held=objects.count, registered=residency.allocations.count;
            reuseBinding=YES;
            CHECK([screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            CHECK(held==objects.count && registered==residency.allocations.count);
            // A bound 4x4 image cannot override the screen-space coordinate
            // ratio, even with no preceding buffers and a warm table.
            MTLTextureDescriptor *target=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                width:960 height:540 mipmapped:NO];
            id<MTLTexture> output=[device newTextureWithDescriptor:target];
            CHECK(output && [screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:output]);
            const uint32_t *scene=(const uint32_t *)bound[1][0];
            CHECK(scene && scene!=aux && scene[31]==0x021c03c0 && scene[32]==0x021c03c0);
            CHECK(aux[31]==0x40004 && aux[32]==0x40004);
            for (unsigned i=0;i<128;i++) CHECK(!scene[33+i]);
            // A tagged output and a tagged sampled view have independent
            // dimensions. Both must invalidate a warm auxiliary upload.
            g3TagScene(output,(G3PlayExtent){1280,720});
            g3TagScene(first,(G3PlayExtent){8,8});
            fs.descriptors[fs.imageAt[0]+2]=7|(7<<14);
            CHECK([screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:output]);
            const uint32_t *scaled=(const uint32_t *)bound[1][0];
            CHECK(scaled && scaled!=scene && scaled[31]==0x021c03c0 && scaled[32]==0x02d00500);
            CHECK(scaled[33]==0x00080008 && !scene[33]);
            // A multisampled guest source can be exposed through a resolved
            // 2D view. Its pixel coordinates must stay in physical space.
            fs.descriptors[fs.imageAt[0]+3]=14u<<28;
            CHECK([screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:output]);
            const uint32_t *ms=(const uint32_t *)bound[1][0];
            CHECK(ms && ms[31]==0x021c03c0 && ms[32]==ms[31] && !ms[33]);
            fs.descriptors[fs.imageAt[0]+3]=0;
            fs.descriptors[fs.imageAt[0]+2]=0;
            reuseBinding=NO;
            [objects removeAllObjects]; [residency.allocations removeAllObjects];
            screen.image=second; screen.sampler=s2;
            CHECK([screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            CHECK([objects containsObject:second] && [objects containsObject:s2] && [residency.allocations containsObject:second]);
            CHECK(imageCalls==2 && samplerCalls==2);
            [objects removeAllObjects]; [residency.allocations removeAllObjects];
            screen.image=base; screen.feedbackCopy=first;
            CHECK([screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            CHECK(screen.copies==1 && [objects containsObject:first] && [residency.allocations containsObject:first]);
            puts("PASS: texture and sampler registration");

            // Real reflected fragment bindings on both sides of the old 12-slot limit.
            d.fragmentFunctionDescriptor=function(library,@"binding_wide");
            id<MTLRenderPipelineState> widePipeline=[compiler newRenderPipelineStateWithDescriptor:d compilerTaskOptions:nil error:&error];
            CHECK(widePipeline && widePipeline.reflection);
            int wideLayout=g3LiveAuxLayout(widePipeline.reflection.fragmentBindings,@"fragment",@"binding_wide");
            G3DrawPipeline *widePlans=g3MakeDrawPipeline(widePipeline,G3_AUX_NONE,wideLayout,&failedFragment);
            CHECK(widePlans && widePlans->state==widePipeline);
            NSArray *wideFragment=widePlans->fragmentPlan;
            CHECK(((const G3StagePlan *)[wideFragment[0] bytes])->auxLayout==G3_AUX_GCN);
            const G3BindingOp *i12=findOp(wideFragment,@"image12"), *i15=findOp(wideFragment,@"image15");
            const G3BindingOp *s12=findOp(wideFragment,@"sampler12"), *s15=findOp(wideFragment,@"sampler15");
            CHECK(i12 && i15 && i12->index==12 && i15->index==15);
            CHECK(s12 && s15 && s12->index==12 && s15->index==15);
            G3Stage wideStage={0};
            // The resolved plan selects the GCN length table at buffer 0.
            wideStage.buffers=1;
            descriptor(wideStage.descriptors+180,0x1000);
            wideStage.bufferAt[0]=180;
            wideStage.images=wideStage.samplers=G3StageTextureLimit;
            for (unsigned i=0;i<G3StageTextureLimit;i++) {
                wideStage.imageAt[i]=i*8;
                wideStage.samplerAt[i]=G3StageTextureLimit*8+i*4;
            }
            CHECK(G3StageTextureLimit==16 && wideStage.samplerAt[15]+4<=G3LiveDescriptorWords);
            screen.image=first; screen.sampler=s1; imageSlots=samplerSlots=0;
            CHECK([screen bindStage:&wideStage plan:wideFragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            const uint32_t *native=(const uint32_t *)bound[1][0];
            CHECK(native && native[14]==16 && !native[31] && !native[32] && bound[1][25]==bound[1][0]+768);
            CHECK((imageSlots & ((1u<<12)|(1u<<15)))==((1u<<12)|(1u<<15)));
            CHECK((samplerSlots & ((1u<<12)|(1u<<15)))==((1u<<12)|(1u<<15)));
            wideStage.images=15;
            CHECK(![screen bindStage:&wideStage plan:wideFragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            wideStage.images=16; wideStage.samplers=15;
            CHECK(![screen bindStage:&wideStage plan:wideFragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            puts("PASS: native wide texture and sampler slots");
            d.fragmentFunctionDescriptor=function(library,@"binding_fragment");

            // A different real pipeline has a separate plan. Verify an
            // alternating lookup and the lifetime of an evicted entry.
            d.vertexFunctionDescriptor=function(library,@"binding_alternate");
            id<MTLRenderPipelineState> other=[compiler newRenderPipelineStateWithDescriptor:d compilerTaskOptions:nil error:&error];
            CHECK(other && other!=pipeline);
            G3DrawPipeline *otherPlans=g3MakeDrawPipeline(other,G3_AUX_NONE,G3_AUX_SCENE,&failedFragment);
            CHECK(otherPlans && otherPlans->state==other);
            CHECK(findOp(otherPlans->vertexPlan,@"constant_alias_7") && !findOp(otherPlans->vertexPlan,@"constant_alias_3"));
            G3PsoResident resident;
            g3PsoResidentInit(&resident,sizeof(G3PipelineKey),2);
            G3PipelineKey a={.vs=1},b={.vs=2},live={.vs=1,.livePS=1};
            CHECK(g3PsoResidentPut(&resident,&a,(__bridge_retained void *)plans,dropDrawEntry,NULL,NULL));
            CHECK(g3PsoResidentPut(&resident,&b,(__bridge_retained void *)otherPlans,dropDrawEntry,NULL,NULL));
            CHECK((__bridge G3DrawPipeline *)g3PsoResidentGet(&resident,&a)==plans);
            CHECK((__bridge G3DrawPipeline *)g3PsoResidentGet(&resident,&b)==otherPlans);
            CHECK(!g3PsoResidentGet(&resident,&live));
            __weak PipelineSpy *weakKey=nil;
            __weak G3DrawPipeline *weakEntry=nil;
            @autoreleasepool {
                PipelineSpy *key=[PipelineSpy new];
                key.reflection=[ReflectionSpy new];
                key.reflection.vertexBindings=@[];
                key.reflection.fragmentBindings=@[];
                weakKey=key;
                G3DrawPipeline *owned=g3MakeDrawPipeline((id)key,G3_AUX_NONE,G3_AUX_NONE,&failedFragment);
                weakEntry=owned;
                CHECK(owned && g3PsoResidentPut(&resident,&live,(__bridge_retained void *)owned,dropDrawEntry,NULL,NULL));
            }
            CHECK(!g3PsoResidentGet(&resident,&a) && g3PsoResidentGet(&resident,&b));
            @autoreleasepool {
                G3DrawPipeline *hit=(__bridge id)g3PsoResidentGet(&resident,&live);
                CHECK(hit && hit==weakEntry && hit->state==(id)weakKey);
            }
            g3PsoResidentDelete(&resident,&live,dropDrawEntry,NULL,NULL);
            CHECK(!weakEntry && !weakKey);
            CHECK(g3PsoResidentPut(&resident,&a,(__bridge_retained void *)plans,dropDrawEntry,NULL,NULL));
            CHECK((__bridge G3DrawPipeline *)g3PsoResidentGet(&resident,&a)==plans);
            g3PsoResidentDestroy(&resident,dropDrawEntry);
            puts("PASS: pipeline plan cache");

            MTLTextureDescriptor *three=[MTLTextureDescriptor new];
            three.textureType=MTLTextureType3D; three.pixelFormat=MTLPixelFormatRGBA8Unorm;
            three.width=three.height=three.depth=2;
            screen.image=[device newTextureWithDescriptor:three];
            CHECK(screen.image);
            CHECK(![screen bindStage:&fs plan:fragment table:(id)fragmentTable objects:objects set:(id)residency output:base]);
            FakeBinding *bad=[FakeBinding new];
            bad.name=@"ssbo_5"; bad.index=5; bad.type=MTLBindingTypeBuffer; bad.access=MTLBindingAccessReadWrite; bad.used=YES;
            NSArray *badPlan=g3BindingStagePlan(@[(id<MTLBinding>)(id)bad],G3_AUX_NONE);
            CHECK(![screen bindStage:&stage plan:badPlan table:g_vt objects:objects set:(id)residency output:base]);
            puts("PASS: invalid resources rejected");
            return 0;
        }
        fprintf(stderr,"macOS 26 or newer required\n");
        return 77;
    }
}

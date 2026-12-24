// SPDX-License-Identifier: GPL-2.0-or-later
// Synthetic Metal 4 pipelines; no game assets and no device installation.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <stdatomic.h>
#import <sys/file.h>
#import <fcntl.h>
#import <unistd.h>
#import "MetalPipelines.h"
#include "LiveRecord.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#define WAIT(s, sec) (dispatch_semaphore_wait((s), dispatch_time(DISPATCH_TIME_NOW, (sec) * NSEC_PER_SEC)) == 0)

@interface CountingCompiler : NSObject {
@public
    atomic_int count, computeCount, libraryCount;
    BOOL blockFirst, fail;
    dispatch_semaphore_t started, releaseFirst;
    id<MTL4Compiler> realCompiler;
}
@end
@implementation CountingCompiler
- (instancetype)init {
    if ((self = [super init])) {
        atomic_init(&count, 0);
        atomic_init(&computeCount, 0);
        atomic_init(&libraryCount, 0);
        started = dispatch_semaphore_create(0);
        releaseFirst = dispatch_semaphore_create(0);
    }
    return self;
}
- (id<MTLDevice>)device { return realCompiler.device; }
- (id<MTLLibrary>)newLibraryWithDescriptor:(MTL4LibraryDescriptor *)descriptor error:(NSError **)error {
    atomic_fetch_add(&libraryCount,1);
    return [realCompiler newLibraryWithDescriptor:descriptor error:error];
}
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTL4PipelineDescriptor *)descriptor
                                               compilerTaskOptions:(MTL4CompilerTaskOptions *)options
                                                             error:(NSError **)error {
    (void)descriptor; (void)options;
    int n = atomic_fetch_add(&count, 1) + 1;
    if (blockFirst && n == 1) {
        dispatch_semaphore_signal(started);
        dispatch_semaphore_wait(releaseFirst, DISPATCH_TIME_FOREVER);
    }
    if (fail) {
        if (error) *error = [NSError errorWithDomain:@"G3PipelineTest" code:7 userInfo:nil];
        return nil;
    }
    if (realCompiler) return [realCompiler newRenderPipelineStateWithDescriptor:descriptor
                                                            compilerTaskOptions:options error:error];
    return (id<MTLRenderPipelineState>)[NSObject new];
}
- (id<MTLComputePipelineState>)newComputePipelineStateWithDescriptor:(MTL4ComputePipelineDescriptor *)descriptor
                                               compilerTaskOptions:(MTL4CompilerTaskOptions *)options
                                                             error:(NSError **)error {
    atomic_fetch_add(&computeCount,1);
    if (fail) {
        if (error) *error=[NSError errorWithDomain:@"G3PipelineTest" code:7 userInfo:nil];
        return nil;
    }
    return [realCompiler newComputePipelineStateWithDescriptor:descriptor compilerTaskOptions:options error:error];
}
@end

@interface OtherDevice : NSObject
@property(nonatomic, strong) id<MTLDevice> original;
@end
@implementation OtherDevice
- (NSString *)name { return _original.name; }
- (MTLArchitecture *)architecture { return _original.architecture; }
- (uint64_t)registryID { return _original.registryID ^ UINT64_C(1); }
@end

static MTL4LibraryFunctionDescriptor *function(id<MTLLibrary> library, NSString *name) {
    MTL4LibraryFunctionDescriptor *f = [MTL4LibraryFunctionDescriptor new];
    f.library = library;
    f.name = name;
    return f;
}

static MTL4RenderPipelineDescriptor *makeDescriptor(id<MTLLibrary> library, NSUInteger stride) {
    MTL4RenderPipelineDescriptor *d = [MTL4RenderPipelineDescriptor new];
    d.vertexFunctionDescriptor = function(library, @"g3_test_vertex");
    d.fragmentFunctionDescriptor = function(library, @"g3_test_fragment");
    d.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
    d.rasterSampleCount = 1;
    d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    MTLVertexDescriptor *v = [MTLVertexDescriptor new];
    v.attributes[0].format = MTLVertexFormatFloat4;
    v.attributes[0].bufferIndex = 16;
    v.layouts[16].stride = stride;
    d.vertexDescriptor = v;
    MTL4PipelineOptions *o = [MTL4PipelineOptions new];
    o.shaderReflection = MTL4ShaderReflectionBindingInfo;
    d.options = o;
    return d;
}

static G3MetalPipelines *cache(id<MTLDevice> device, id compiler, id<MTLLibrary> library,
                               NSData *bytes, NSURL *url) {
    return [[G3MetalPipelines alloc] initWithDevice:device compiler:compiler guest:library supplement:nil
                                          guestData:bytes supplementData:nil manifestURL:url];
}

@interface G3MetalPipelines (PathFixture)
- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                         guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                     guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                        caches:(NSURL *)caches documents:(NSURL *)documents;
@end

// Exercise actual Metal 4 rendering and dispatch with the PSOs under test,
// compare every pixel and compute output byte across separate processes.
static int executeExpected(id<MTLDevice> device,id<MTLRenderPipelineState> render,id<MTLComputePipelineState> kernel,
                           NSURL *output,const uint8_t expected[4]) {
    enum { W=16,H=16,Row=256 };
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                           width:W height:H mipmapped:NO];
    d.storageMode=MTLStorageModePrivate; d.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> texture=[device newTextureWithDescriptor:d];
    const float points[]={-1,-1,0,1, 3,-1,0,1, -1,3,0,1};
    id<MTLBuffer> vertices=[device newBufferWithBytes:points length:sizeof(points) options:MTLResourceStorageModeShared];
    id<MTLBuffer> pixels=[device newBufferWithLength:Row*H options:MTLResourceStorageModeShared];
    id<MTLBuffer> computed=[device newBufferWithLength:W*sizeof(uint32_t) options:MTLResourceStorageModeShared];
    id<MTL4CommandQueue> queue=[device newMTL4CommandQueue];
    id<MTL4CommandBuffer> cmd=[device newCommandBuffer];
    id<MTL4CommandAllocator> allocator=[device newCommandAllocator];
    id<MTLResidencySet> residency=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:nil];
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=17;
    id<MTL4ArgumentTable> renderTable=[device newArgumentTableWithDescriptor:layout error:nil];
    layout.maxBufferBindCount=1;
    id<MTL4ArgumentTable> computeTable=[device newArgumentTableWithDescriptor:layout error:nil];
    CHECK(texture && vertices && pixels && computed && queue && cmd && allocator && residency && renderTable && computeTable);
    [renderTable setAddress:vertices.gpuAddress atIndex:16];
    [computeTable setAddress:computed.gpuAddress atIndex:0];
    [residency addAllocations:(id<MTLAllocation>[]){texture,vertices,pixels,computed} count:4];
    [residency commit];
    memset(pixels.contents,0,pixels.length);
    memset(computed.contents,0,computed.length);

    [cmd beginCommandBufferWithAllocator:allocator]; [cmd useResidencySet:residency];
    MTL4RenderPassDescriptor *p=[MTL4RenderPassDescriptor new];
    p.colorAttachments[0].texture=texture;
    p.colorAttachments[0].loadAction=MTLLoadActionClear;
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    p.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,0);
    id<MTL4RenderCommandEncoder> e=[cmd renderCommandEncoderWithDescriptor:p];
    CHECK(e);
    [e setRenderPipelineState:render]; [e setArgumentTable:renderTable atStages:MTLRenderStageVertex];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e barrierAfterStages:MTLStageFragment beforeQueueStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
    [e endEncoding];
    id<MTL4ComputeCommandEncoder> compute=[cmd computeCommandEncoder];
    CHECK(compute);
    [compute barrierAfterQueueStages:MTLStageFragment beforeStages:MTLStageBlit visibilityOptions:MTL4VisibilityOptionDevice];
    [compute copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                  sourceSize:MTLSizeMake(W,H,1) toBuffer:pixels destinationOffset:0 destinationBytesPerRow:Row
         destinationBytesPerImage:Row*H];
    [compute setComputePipelineState:kernel]; [compute setArgumentTable:computeTable];
    [compute dispatchThreads:MTLSizeMake(W,1,1) threadsPerThreadgroup:MTLSizeMake(W,1,1)];
    [compute endEncoding]; [cmd endCommandBuffer];
    MTL4CommitOptions *opt=[MTL4CommitOptions new];
    dispatch_semaphore_t finished=dispatch_semaphore_create(0);
    __block NSError *failure=nil;
    [opt addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        failure=feedback.error;
        dispatch_semaphore_signal(finished);
    }];
    id<MTL4CommandBuffer> buffers[]={cmd};
    [queue commit:buffers count:1 options:opt];
    CHECK(WAIT(finished,5) && !failure);
    NSMutableData *result=[NSMutableData data];
    for (unsigned y=0;y<H;++y) {
        const uint8_t *row=(const uint8_t *)pixels.contents+y*Row;
        for (unsigned x=0;x<W;++x) CHECK(memcmp(row+x*4,expected,4)==0);
        [result appendBytes:row length:W*4];
    }
    for (unsigned x=0;x<W;++x) CHECK(((const uint32_t *)computed.contents)[x]==x+7);
    [result appendBytes:computed.contents length:computed.length];
    CHECK([result writeToURL:output atomically:YES]);
    return 0;
}

static int execute(id<MTLDevice> device,id<MTLRenderPipelineState> render,id<MTLComputePipelineState> kernel,
                   NSURL *output) {
    const uint8_t expected[]={153,102,51,255};
    return executeExpected(device,render,kernel,output,expected);
}

@interface G3MetalPipelines (LiveVariantPathFixture)
- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                         guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                     guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                        caches:(NSURL *)caches documents:(NSURL *)documents liveImageDigest:(NSData *)digest;
@end

static void fixtureWriteLE32(uint8_t *p,uint32_t n) {
    for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(n>>(i*8));
}

static NSData *syntheticLiveRecord(NSString *source,unsigned variant) {
    NSData *text=[source dataUsingEncoding:NSUTF8StringEncoding];
    const uint8_t guestCode[]={0x12,0,0,0,0x34,0,0,0};
    const uint8_t fixtureBlob[]={'G','C','N','S',(uint8_t)variant};
    const size_t signedSize=G3LiveRecordHeader+sizeof fixtureBlob+text.length;
    NSMutableData *result=[NSMutableData dataWithLength:signedSize+G3LiveRecordDigest];
    uint8_t *b=result.mutableBytes;
    memcpy(b,"G3LREC01",8);
    fixtureWriteLE32(b+8,0x12345678); // same guest program, distinct specializations
    fixtureWriteLE32(b+20,sizeof guestCode);
    fixtureWriteLE32(b+24,sizeof fixtureBlob);
    fixtureWriteLE32(b+28,(uint32_t)text.length);
    CC_SHA256(guestCode,sizeof guestCode,b+32);
    memcpy(b+G3LiveRecordHeader,fixtureBlob,sizeof fixtureBlob);
    memcpy(b+G3LiveRecordHeader+sizeof fixtureBlob,text.bytes,text.length);
    CC_SHA256(b,(CC_LONG)signedSize,b+signedSize);
    G3LiveRecordView parsed;
    return g3ParseLiveRecord(result.bytes,result.length,&parsed) ? [result copy] : nil;
}

// The fixture starts with two source variants that have the same legacy
// entry name. Each process loads a fresh compiler and the same paired bank.
static int checkedLiveRound(NSString *phase,NSURL *root,id<MTLDevice> device,id<MTLLibrary> base,
                            NSData *baseBytes,unsigned variant) {
    BOOL warm=[phase isEqual:@"checked-warm"];
    BOOL corrupt=[phase isEqual:@"checked-corrupt"];
    CHECK(variant<2 && (warm || corrupt || [phase isEqual:@"checked-cold"]));
    NSString *rgba=variant ? @"0,1,0,1" : @"1,0,0,1";
    NSString *source=[NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "fragment float4 g3_live() { return float4(%@); }\n",rgba];
    NSData *record=syntheticLiveRecord(source,variant);
    CHECK(record);
    CountingCompiler *direct=[CountingCompiler new];
    direct->realCompiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:nil];
    CHECK(direct->realCompiler);
    direct->fail=warm;
    const uint8_t imageDigest[32]={0xd1,0xe5};
    G3MetalPipelines *p=[[G3MetalPipelines alloc] initWithDevice:device compiler:(id)direct guest:base
        supplement:nil guestData:baseBytes supplementData:nil
        caches:[root URLByAppendingPathComponent:@"Caches" isDirectory:YES] documents:nil
        liveImageDigest:[NSData dataWithBytes:imageDigest length:sizeof imageDigest]];
    CHECK(p);
    [p waitUntilIdle];
    NSArray<NSData *> *restored=[p acceptedLiveVariantRecords];
    CHECK([restored containsObject:record]==warm);
    NSString *name=nil;
    id<MTLLibrary> live=[p liveVariantLibraryForRecord:record entryName:&name];
    CHECK(live && name && ![name isEqual:@"g3_live"] && [live.functionNames containsObject:name]);
    MTL4RenderPipelineDescriptor *d=makeDescriptor(base,16);
    d.fragmentFunctionDescriptor=function(live,name);
    // The same human-readable key deliberately cannot disambiguate variants.
    // The actual function descriptor must keep archive identities distinct.
    id<MTLRenderPipelineState> render=[p pipelineForKey:@"checked-live/g3_live" descriptor:d error:nil];
    CHECK(render && render.reflection);
    if (!corrupt) CHECK([p liveArchiveProducedPipeline:render]==warm);
    MTL4ComputePipelineDescriptor *c=[MTL4ComputePipelineDescriptor new];
    c.computeFunctionDescriptor=function(base,@"g3_test_compute");
    id<MTLComputePipelineState> kernel=[direct->realCompiler newComputePipelineStateWithDescriptor:c
        compilerTaskOptions:nil error:nil];
    CHECK(kernel);
    const uint8_t expected[]={0,variant ? 255 : 0,variant ? 0 : 255,255};
    NSURL *out=[root URLByAppendingPathComponent:[NSString stringWithFormat:@"%@-%u.gpu",phase,variant]];
    CHECK(!executeExpected(device,render,kernel,out,expected));
    [p rememberAcceptedLiveVariant:record];
    [p waitUntilIdle];
    G3ArchiveCounts stats=p.archiveCounts;
    CHECK(!atomic_load(&direct->count));
    if (warm) CHECK(stats.renderHits==1 && !stats.compiled && !stats.saved);
    else if (!corrupt) CHECK(!stats.renderHits && stats.compiled==1 && stats.saved==1);
    printf("checked %s variant=%u hit=%llu compiled=%llu saved=%llu libraryBuilds=%d entry=%s\n",
           phase.UTF8String,variant,(unsigned long long)stats.renderHits,(unsigned long long)stats.compiled,
           (unsigned long long)stats.saved,atomic_load(&direct->libraryCount),name.UTF8String);
    return 0;
}

static int seedManifestRound(NSString *phase,NSURL *root,id<MTLDevice> device,id<MTLLibrary> library,NSData *bytes) {
    BOOL collect=[phase isEqual:@"seed-capture"], userStale=[phase isEqual:@"seed-user-stale"];
    BOOL userMalformed=[phase isEqual:@"seed-user-malformed"];
    BOOL warm=[phase isEqual:@"seed-warm"] || userStale || userMalformed;
    BOOL empty=[phase isEqual:@"seed-empty"], stale=[phase isEqual:@"seed-stale"], invalid=[phase isEqual:@"seed-stage"];
    CHECK(collect || warm || empty || stale || invalid);
    NSString *sid=[@"1" stringByPaddingToLength:64 withString:@"1" startingAtIndex:0];
    NSURL *caches=[root URLByAppendingPathComponent:@"Caches" isDirectory:YES];
    NSData *seed=nil;
    if (!collect) {
        if (empty) seed=[@"# GOW3-PSO-SEED-1\t-\n" dataUsingEncoding:NSUTF8StringEncoding];
        else {
            NSString *capture=[[NSString alloc] initWithContentsOfURL:[root URLByAppendingPathComponent:@"captured.tsv"]
                                                            encoding:NSUTF8StringEncoding error:nil];
            CHECK([capture hasPrefix:[@"# GOW3-PSO-CAPTURE-1\t" stringByAppendingString:sid]]);
            NSString *text=[capture stringByReplacingOccurrencesOfString:@"# GOW3-PSO-CAPTURE-1" withString:@"# GOW3-PSO-SEED-1"];
            if (invalid) text=[text stringByReplacingOccurrencesOfString:@"g3_test_compute" withString:@"g3_test_vertex"];
            if (userMalformed) text=[text stringByReplacingOccurrencesOfString:@"GOW3-PSO-SEED-1" withString:@"broken-seed"];
            seed=[text dataUsingEncoding:NSUTF8StringEncoding];
        }
    }
    if (stale || userStale) sid=[@"2" stringByPaddingToLength:64 withString:@"2" startingAtIndex:0];
    CountingCompiler *compiler=[CountingCompiler new];
    compiler->realCompiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:nil];
    G3MetalPipelines *p=[[G3MetalPipelines alloc] initWithDevice:device compiler:(id)compiler guest:library
        supplement:nil guestData:bytes supplementData:nil caches:caches documents:nil
        liveImageDigest:nil seedData:seed shaderID:sid];
    CHECK(p);
    [p waitUntilIdle];
    if (!collect && !warm) {
        CHECK(atomic_load(&compiler->count)==(invalid ? 1 : 0) && !atomic_load(&compiler->computeCount));
        return 0;
    }
    CHECK(atomic_load(&compiler->count)==warm && atomic_load(&compiler->computeCount)==warm);
    MTL4ComputePipelineDescriptor *c=[MTL4ComputePipelineDescriptor new];
    c.computeFunctionDescriptor=function(library,@"g3_test_compute");
    id<MTLRenderPipelineState> render=[p pipelineForKey:@"seed-render" descriptor:makeDescriptor(library,16) error:nil];
    id<MTLComputePipelineState> kernel=[p computeForKey:@"seed-compute" descriptor:c error:nil];
    CHECK(render && kernel);
    CHECK(atomic_load(&compiler->count)==1 && atomic_load(&compiler->computeCount)==1);
    CHECK(!execute(device,render,kernel,[root URLByAppendingPathComponent:[phase stringByAppendingString:@".gpu"]]));
    [p waitUntilIdle];
    return 0;
}

static int macArchiveRound(NSString *phase,NSURL *root,id<MTLDevice> device,id<MTLLibrary> library,NSData *bytes) {
    CountingCompiler *direct=[CountingCompiler new];
    direct->realCompiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:nil];
    CHECK(direct->realCompiler);
    BOOL binaryOnly=[phase isEqual:@"binary-only"], manifestOnly=[phase isEqual:@"manifest-only"];
    BOOL warm=[phase isEqual:@"warm"] || binaryOnly, off=[phase isEqual:@"off"], blocked=[phase isEqual:@"blocked"],
        noPrewarm=[phase isEqual:@"no-prewarm"], busy=[phase isEqual:@"busy"],
        shaderChanged=[phase isEqual:@"shader-mismatch"];
    direct->fail=warm; // cannot pass warm test using an ordinary build
    if (shaderChanged) bytes=[bytes subdataWithRange:NSMakeRange(0,bytes.length-1)];
    NSURL *caches=[root URLByAppendingPathComponent:@"Caches" isDirectory:YES];
    G3MetalPipelines *p=[[G3MetalPipelines alloc] initWithDevice:device compiler:(id)direct guest:library
           supplement:nil guestData:bytes supplementData:nil caches:caches documents:nil];
    [p waitUntilIdle];
    G3ArchiveCounts startup=p.archiveCounts;
    unsigned startupR=(unsigned)atomic_load(&direct->count), startupC=(unsigned)atomic_load(&direct->computeCount);
    if (off || noPrewarm || binaryOnly) CHECK(!startupR && !startupC && !startup.renderHits && !startup.computeHits);
    if (manifestOnly) CHECK(startupR==1 && startupC==1 && !startup.renderHits && !startup.computeHits);
    if ([phase isEqual:@"warm"]) CHECK(startup.renderHits==1 && startup.computeHits==1 && !startupR && !startupC);
    MTL4ComputePipelineDescriptor *d=[MTL4ComputePipelineDescriptor new];
    d.computeFunctionDescriptor=function(library,@"g3_test_compute");
    id<MTLRenderPipelineState> render=[p pipelineForKey:@"real-first" descriptor:makeDescriptor(library,16) error:nil];
    id<MTLComputePipelineState> kernel=[p computeForKey:@"real-compute" descriptor:d error:nil];
    CHECK(render && render.reflection && kernel);
    CHECK([p pipelineForKey:@"real-first" descriptor:makeDescriptor(library,16) error:nil]==render);
    CHECK([p computeForKey:@"real-compute" descriptor:d error:nil]==kernel);
    CHECK(!execute(device,render,kernel,[root URLByAppendingPathComponent:[phase stringByAppendingPathExtension:@"gpu"]]));
    [p waitUntilIdle];
    G3ArchiveCounts c=p.archiveCounts;
    unsigned directR=(unsigned)atomic_load(&direct->count),directC=(unsigned)atomic_load(&direct->computeCount);
    printf("startup %s renderHit=%llu computeHit=%llu directRender=%u directCompute=%u\n",
           phase.UTF8String,(unsigned long long)startup.renderHits,(unsigned long long)startup.computeHits,startupR,startupC);
    printf("macArchive %s renderHit=%llu computeHit=%llu captured=%llu saved=%llu directRender=%u directCompute=%u\n",
           phase.UTF8String,(unsigned long long)c.renderHits,(unsigned long long)c.computeHits,
           (unsigned long long)c.compiled,(unsigned long long)c.saved,directR,directC);
    if (warm) CHECK(c.renderHits==1 && c.computeHits==1 && !c.compiled && !c.saved && !directR && !directC);
    else if (off || blocked || busy || noPrewarm || manifestOnly)
        CHECK(!c.renderHits && !c.computeHits && !c.compiled && !c.saved && directR==1 && directC==1);
    else CHECK(!c.renderHits && !c.computeHits && c.compiled==2 && c.saved==1 && !directR && !directC);
    return 0;
}

static int archiveRound(NSString *mode,NSURL *root,id<MTLDevice> device,id<MTLLibrary> library,NSData *bytes) {
    CountingCompiler *direct=[CountingCompiler new];
    direct->fail=YES; // no direct compiler can manufacture a passing hit
    BOOL visible=[mode hasPrefix:@"visible-"];
    if (visible) mode=[mode substringFromIndex:8];
    NSURL *documents=[root URLByAppendingPathComponent:@"Documents" isDirectory:YES];
    if (visible && ![NSFileManager.defaultManager createDirectoryAtURL:documents
                          withIntermediateDirectories:YES attributes:nil error:nil]) return 1;
    NSURL *cacheRoot=visible ? [documents URLByAppendingPathComponent:@"shader-cache" isDirectory:YES] : root;
    NSURL *manifest=[cacheRoot URLByAppendingPathComponent:@"pso_user.tsv"];
    NSURL *archive=[cacheRoot URLByAppendingPathComponent:@"pso_archive" isDirectory:YES];
    NSURL *trust=visible ? [root URLByAppendingPathComponent:@"private" isDirectory:YES] : nil;
    BOOL seed=[mode isEqual:@"seed"], append=[mode isEqual:@"append"], mismatch=[mode isEqual:@"mismatch"];
    NSData *identity=mismatch ? [bytes subdataWithRange:NSMakeRange(0,bytes.length-1)] : bytes;
    G3MetalPipelines *p=[[G3MetalPipelines alloc] initWithDevice:device compiler:(id)direct
        guest:library supplement:nil guestData:identity supplementData:nil manifestURL:manifest
        archiveDirectory:archive trustedDirectory:trust];
    [p waitUntilIdle];
    if ([mode isEqual:@"rebuild-tampered"]) {
        CHECK(p.archiveCounts.renderHits==0 && p.archiveCounts.computeHits==0);
        CHECK(p.archiveCounts.compiled==3 && p.archiveCounts.saved==1);
        CHECK(atomic_load(&direct->count)==0 && atomic_load(&direct->computeCount)==0);
        return 0;
    }
    if ([mode isEqual:@"blocked"]) {
        CHECK(p.archiveCounts.renderHits==0 && p.archiveCounts.computeHits==0 && p.archiveCounts.compiled==0);
        CHECK(![p pipelineForKey:@"first" descriptor:makeDescriptor(library,16) error:nil]);
        CHECK(atomic_load(&direct->count)==1);
        [p waitUntilIdle];
        return 0;
    }
    if (mismatch) {
        CHECK(p.archiveCounts.renderHits==0 && p.archiveCounts.computeHits==0);
        CHECK(p.archiveCounts.compiled==0); // rejects the old description index too
        return 0;
    }
    MTL4RenderPipelineDescriptor *a=makeDescriptor(library,16), *b=makeDescriptor(library,32);
    MTL4ComputePipelineDescriptor *c=[MTL4ComputePipelineDescriptor new];
    c.computeFunctionDescriptor=function(library,@"g3_test_compute");
    NSError *error=nil;
    id<MTLRenderPipelineState> ra=[p pipelineForKey:@"first" descriptor:a error:&error];
    if (!ra) fprintf(stderr,"archive first render error: %s\n",error.localizedDescription.UTF8String);
    CHECK(ra && ra.reflection!=nil);
    id<MTLComputePipelineState> ca=[p computeForKey:@"compute" descriptor:c error:&error];
    if (!ca) fprintf(stderr,"archive compute error: %s\n",error.localizedDescription.UTF8String);
    CHECK(ca!=nil);
    if (!seed) {
        CHECK(p.archiveCounts.renderHits>=1 && p.archiveCounts.computeHits==1);
        CHECK(p.archiveCounts.compiled==0); // old PSOs came from archive, not capture
        id<MTLRenderPipelineState> rb=[p pipelineForKey:@"second" descriptor:b error:&error];
        CHECK(rb && rb.reflection!=nil && rb!=ra);
    }
    [p waitUntilIdle];
    G3ArchiveCounts counts=p.archiveCounts;
    printf("archive %s: renderHits=%llu computeHits=%llu compiled=%llu writes=%llu\n",mode.UTF8String,
           (unsigned long long)counts.renderHits,(unsigned long long)counts.computeHits,
           (unsigned long long)counts.compiled,(unsigned long long)counts.saved);
    CHECK(atomic_load(&direct->count)==0 && atomic_load(&direct->computeCount)==0);
    if (seed) CHECK(counts.renderHits==0 && counts.computeHits==0 && counts.compiled==2 && counts.saved==1);
    else if (append) CHECK(counts.renderHits==1 && counts.computeHits==1 && counts.compiled==1 && counts.saved==1);
    else CHECK([mode isEqual:@"reload"] && counts.renderHits==2 && counts.computeHits==1 && counts.compiled==0 && counts.saved==0);
    return 0;
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc != 3 && argc != 4 && argc != 5) return 2;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device || ![device supportsFamily:MTLGPUFamilyMetal4]) {
            fprintf(stderr, "Metal 4 device unavailable\n");
            return 77;
        }
        NSData *bytes = [NSData dataWithContentsOfFile:@(argv[1])];
        CHECK(bytes.length > 0);
        dispatch_data_t libData = dispatch_data_create(bytes.bytes, bytes.length, nil, ^{ (void)bytes; });
        NSError *error = nil;
        id<MTLLibrary> library = [device newLibraryWithData:libData error:&error];
        CHECK(library != nil);
        if (argc==5) {
            NSString *phase=@(argv[3]);
            if (![phase hasPrefix:@"checked-"] || (strcmp(argv[4],"0") && strcmp(argv[4],"1"))) return 2;
            return checkedLiveRound(phase,[NSURL fileURLWithPath:@(argv[2]) isDirectory:YES],
                                    device,library,bytes,(unsigned)(argv[4][0]-'0'));
        }
        if (argc==4) {
            NSString *mode=@(argv[3]);
            NSURL *root=[NSURL fileURLWithPath:@(argv[2]) isDirectory:YES];
            if ([mode hasPrefix:@"seed-"]) return seedManifestRound(mode,root,device,library,bytes);
            if ([mode hasPrefix:@"mac-"]) return macArchiveRound([mode substringFromIndex:4],root,device,library,bytes);
            return archiveRound(mode,root,device,library,bytes);
        }
        MTL4RenderPipelineDescriptor *a = makeDescriptor(library, 16);
        MTL4RenderPipelineDescriptor *b = makeDescriptor(library, 32);
        NSURL *url = [NSURL fileURLWithPath:@(argv[2])];
        [NSFileManager.defaultManager removeItemAtURL:url error:nil];

        // A real native Metal 4 compiler produces a pipeline and reflection.
        id<MTL4Compiler> compiler = [device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
        CHECK(compiler != nil);
        NSURL *realURL = [url.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"real-manifest.tsv"];
        [NSFileManager.defaultManager removeItemAtURL:realURL error:nil];
        CountingCompiler *realCounting = [CountingCompiler new];
        realCounting->realCompiler = compiler;
        G3MetalPipelines *real = cache(device, (id)realCounting, library, bytes, realURL);
        id<MTLRenderPipelineState> p = [real pipelineForKey:@"real" descriptor:a error:&error];
        if (!p) fprintf(stderr, "Metal pipeline: %s\n", error.localizedDescription.UTF8String);
        CHECK(p != nil && p.reflection != nil);
        CHECK([real pipelineForKey:@"real" descriptor:a error:&error] == p);
        [real waitUntilIdle];
        CHECK(atomic_load(&realCounting->count) == 1);
        CountingCompiler *restoredCompiler = [CountingCompiler new];
        restoredCompiler->realCompiler = compiler;
        G3MetalPipelines *realRestored = cache(device, (id)restoredCompiler, library, bytes, realURL);
        [realRestored waitUntilIdle];
        CHECK(atomic_load(&restoredCompiler->count) == 1);
        id<MTLRenderPipelineState> restored = [realRestored pipelineForKey:@"real" descriptor:a error:&error];
        CHECK(restored != nil && restored.reflection != nil);
        CHECK(atomic_load(&restoredCompiler->count) == 1);

        // The same requested pipeline waits for one in-flight background build.
        // An unrelated demand bypasses the queued prewarms and can complete.
        CountingCompiler *pending = [CountingCompiler new];
        pending->blockFirst = YES;
        G3MetalPipelines *parallel = cache(device, (id)pending, library, bytes, nil);
        [parallel prewarmKey:@"a" descriptor:a];
        CHECK(WAIT(pending->started, 5));
        dispatch_semaphore_t aDone = dispatch_semaphore_create(0), bDone = dispatch_semaphore_create(0);
        __block id<MTLRenderPipelineState> pa = nil, pb = nil;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            pa = [parallel pipelineForKey:@"a" descriptor:a error:nil];
            dispatch_semaphore_signal(aDone);
        });
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            pb = [parallel pipelineForKey:@"b" descriptor:b error:nil];
            dispatch_semaphore_signal(bDone);
        });
        CHECK(WAIT(bDone, 5));
        CHECK(pb != nil && atomic_load(&pending->count) == 2);
        CHECK(dispatch_semaphore_wait(aDone, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC)) != 0);
        dispatch_semaphore_signal(pending->releaseFirst);
        CHECK(WAIT(aDone, 5));
        [parallel waitUntilIdle];
        CHECK(pa != nil && [parallel pipelineForKey:@"a" descriptor:a error:nil] == pa);
        CHECK(atomic_load(&pending->count) == 2);

        // Successful distinct descriptors survive a new cache, even when the
        // caller supplies the same hint for two vertex layouts.
        CountingCompiler *first = [CountingCompiler new];
        G3MetalPipelines *writer = cache(device, (id)first, library, bytes, url);
        CHECK([writer pipelineForKey:@"layout" descriptor:a error:nil] != nil);
        CHECK([writer pipelineForKey:@"layout" descriptor:b error:nil] != nil);
        MTL4RenderPipelineDescriptor *c = [a copy];
        c.colorAttachments[0].writeMask = MTLColorWriteMaskRed;
        CHECK([writer pipelineForKey:@"layout" descriptor:c error:nil] != nil);
        [writer waitUntilIdle];
        CHECK(atomic_load(&first->count) == 3);
        NSData *manifest = [NSData dataWithContentsOfURL:url];
        CHECK(manifest.length > 0);
        NSString *manifestText=[[NSString alloc] initWithData:manifest encoding:NSUTF8StringEncoding];
        NSArray *lines=[manifestText componentsSeparatedByString:@"\n"];
        CHECK(lines.count==5 && [lines[0] hasPrefix:@"# GOW3-PSO-1\t"]);
        CountingCompiler *second = [CountingCompiler new];
        G3MetalPipelines *reader = cache(device, (id)second, library, bytes, url);
        [reader waitUntilIdle];
        CHECK(atomic_load(&second->count) == 3);
        CHECK([reader pipelineForKey:@"layout" descriptor:a error:nil] != nil);
        CHECK([reader pipelineForKey:@"layout" descriptor:b error:nil] != nil);
        CHECK([reader pipelineForKey:@"layout" descriptor:c error:nil] != nil);
        CHECK(atomic_load(&second->count) == 3);

        // Device identity is part of the manifest stamp as well.
        OtherDevice *otherDevice = [OtherDevice new]; otherDevice.original = device;
        CountingCompiler *otherCompiler = [CountingCompiler new];
        G3MetalPipelines *otherCache = cache((id<MTLDevice>)(id)otherDevice, (id)otherCompiler, library, bytes, url);
        [otherCache waitUntilIdle];
        CHECK(atomic_load(&otherCompiler->count) == 0);

        // Shader-content changes invalidate an otherwise identical manifest.
        NSMutableData *changed = [bytes mutableCopy];
        const uint8_t extra = 1; [changed appendBytes:&extra length:1];
        CountingCompiler *changedCompiler = [CountingCompiler new];
        G3MetalPipelines *changedCache = cache(device, (id)changedCompiler, library, changed, url);
        [changedCache waitUntilIdle];
        CHECK(atomic_load(&changedCompiler->count) == 0);
        CHECK([changedCache pipelineForKey:@"layout" descriptor:a error:nil] != nil);
        CHECK(atomic_load(&changedCompiler->count) == 1);
        [changedCache waitUntilIdle];

        // The supplementary library bytes independently invalidate it.
        NSURL *suppURL = [url.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"supplement.tsv"];
        [NSFileManager.defaultManager removeItemAtURL:suppURL error:nil];
        CountingCompiler *suppCompiler = [CountingCompiler new];
        G3MetalPipelines *suppCache = [[G3MetalPipelines alloc] initWithDevice:device compiler:(id)suppCompiler
            guest:library supplement:library guestData:bytes supplementData:bytes manifestURL:suppURL];
        CHECK([suppCache pipelineForKey:@"supp" descriptor:a error:nil] != nil);
        [suppCache waitUntilIdle];
        CountingCompiler *suppChangedCompiler = [CountingCompiler new];
        G3MetalPipelines *suppChanged = [[G3MetalPipelines alloc] initWithDevice:device compiler:(id)suppChangedCompiler
            guest:library supplement:library guestData:bytes supplementData:changed manifestURL:suppURL];
        [suppChanged waitUntilIdle];
        CHECK(atomic_load(&suppChangedCompiler->count) == 0);

        // A malformed row is ignored; another valid row can still prewarm.
        NSMutableArray *badLines=[lines mutableCopy];
        NSData *row=[[lines[1] substringFromIndex:2] dataUsingEncoding:NSUTF8StringEncoding];
        NSMutableArray *record=[NSJSONSerialization JSONObjectWithData:row options:NSJSONReadingMutableContainers error:nil];
        record[1][2][0]=@3; // not a supported sample count
        NSData *badRow=[NSJSONSerialization dataWithJSONObject:record options:0 error:nil];
        badLines[1]=[@"R\t" stringByAppendingString:[[NSString alloc] initWithData:badRow encoding:NSUTF8StringEncoding]];
        CHECK([[badLines componentsJoinedByString:@"\n"] writeToURL:url atomically:YES encoding:NSUTF8StringEncoding error:nil]);
        CountingCompiler *bad = [CountingCompiler new];
        G3MetalPipelines *invalidRow = cache(device, (id)bad, library, bytes, url);
        [invalidRow waitUntilIdle];
        CHECK(atomic_load(&bad->count) == 2);

        // Oversized or unparseable input is ignored.
        NSMutableData *huge = [NSMutableData dataWithLength:2 * 1024 * 1024 + 1];
        CHECK([huge writeToURL:url atomically:YES]);
        CountingCompiler *large = [CountingCompiler new];
        G3MetalPipelines *invalidFile = cache(device, (id)large, library, bytes, url);
        [invalidFile waitUntilIdle];
        CHECK(atomic_load(&large->count) == 0);

        // Failed builds return their Metal error and are never recorded as hits.
        CountingCompiler *fail = [CountingCompiler new]; fail->fail = YES; fail->blockFirst = YES;
        G3MetalPipelines *failed = cache(device, (id)fail, library, bytes, nil);
        [failed prewarmKey:@"fail" descriptor:a];
        CHECK(WAIT(fail->started, 5));
        dispatch_semaphore_t ready = dispatch_semaphore_create(0), failedDone = dispatch_semaphore_create(0);
        __block NSError *failure1 = nil, *failure2 = nil;
        __block id<MTLRenderPipelineState> failed1 = nil, failed2 = nil;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            dispatch_semaphore_signal(ready);
            failed1 = [failed pipelineForKey:@"fail" descriptor:a error:&failure1];
            dispatch_semaphore_signal(failedDone);
        });
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            dispatch_semaphore_signal(ready);
            failed2 = [failed pipelineForKey:@"fail" descriptor:a error:&failure2];
            dispatch_semaphore_signal(failedDone);
        });
        CHECK(WAIT(ready, 5) && WAIT(ready, 5));
        CHECK(dispatch_semaphore_wait(failedDone, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC)) != 0);
        CHECK(atomic_load(&fail->count) == 1);
        dispatch_semaphore_signal(fail->releaseFirst);
        CHECK(WAIT(failedDone, 5) && WAIT(failedDone, 5));
        CHECK(!failed1 && !failed2 && [failure1.domain isEqual:@"G3PipelineTest"] &&
              [failure2.domain isEqual:@"G3PipelineTest"]);
        CHECK(atomic_load(&fail->count) == 1);
        error = nil;
        CHECK(![failed pipelineForKey:@"fail" descriptor:a error:&error]);
        CHECK([error.domain isEqual:@"G3PipelineTest"] && error.code == 7);
        CHECK(atomic_load(&fail->count) == 2);

        // Advanced descriptors are compiled directly rather than inaccurately
        // serializing function constants or silently using the wrong pipeline.
        CountingCompiler *advancedCompiler = [CountingCompiler new];
        G3MetalPipelines *advanced = cache(device, (id)advancedCompiler, library, bytes, nil);
        MTL4RenderPipelineDescriptor *special = [a copy];
        MTL4SpecializedFunctionDescriptor *function = [MTL4SpecializedFunctionDescriptor new];
        function.functionDescriptor = special.vertexFunctionDescriptor;
        special.vertexFunctionDescriptor = function;
        CHECK([advanced pipelineForKey:@"special" descriptor:special error:nil] != nil);
        CHECK([advanced pipelineForKey:@"special" descriptor:special error:nil] != nil);
        CHECK(atomic_load(&advancedCompiler->count) == 2);
        [advanced waitUntilIdle];
        puts("Metal 4 pipeline cache checks passed");
        return 0;
    }
}

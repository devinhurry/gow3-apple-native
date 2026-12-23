// SPDX-License-Identifier: GPL-2.0-or-later
// Synthetic Metal 4 pipelines; no game assets and no device installation.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <stdatomic.h>
#import "MetalPipelines.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#define WAIT(s, sec) (dispatch_semaphore_wait((s), dispatch_time(DISPATCH_TIME_NOW, (sec) * NSEC_PER_SEC)) == 0)

@interface CountingCompiler : NSObject {
@public
    atomic_int count;
    BOOL blockFirst, fail;
    dispatch_semaphore_t started, releaseFirst;
    id<MTL4Compiler> realCompiler;
}
@end
@implementation CountingCompiler
- (instancetype)init {
    if ((self = [super init])) {
        atomic_init(&count, 0);
        started = dispatch_semaphore_create(0);
        releaseFirst = dispatch_semaphore_create(0);
    }
    return self;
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

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc != 3) return 2;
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
        MTL4RenderPipelineDescriptor *a = makeDescriptor(library, 16);
        MTL4RenderPipelineDescriptor *b = makeDescriptor(library, 32);
        NSURL *url = [NSURL fileURLWithPath:@(argv[2])];
        [NSFileManager.defaultManager removeItemAtURL:url error:nil];

        // A real native Metal 4 compiler produces a pipeline and reflection.
        id<MTL4Compiler> compiler = [device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
        CHECK(compiler != nil);
        NSURL *realURL = [url.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"real-manifest.json"];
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
        NSMutableDictionary *root = [NSJSONSerialization JSONObjectWithData:manifest options:NSJSONReadingMutableContainers error:nil];
        CHECK([root[@"records"] count] == 3);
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
        NSURL *suppURL = [url.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"supplement.json"];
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
        NSMutableArray *records = root[@"records"];
        records[0][1][2][0] = @3; // not a supported sample count
        NSData *badRow = [NSJSONSerialization dataWithJSONObject:root options:0 error:nil];
        CHECK([badRow writeToURL:url atomically:YES]);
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

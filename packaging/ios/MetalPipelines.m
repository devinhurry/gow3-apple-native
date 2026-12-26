// SPDX-License-Identifier: GPL-2.0-or-later
#import "PsoPriority.h"
#import "MetalPipelines.h"
#include "PsoArchivePolicy.h"
#include "GuestAux.h"
#include "PsoResident.h"
#include "PsoArchivePlan.h"
#import "PsoExactKey.h"
#import "MobileLog.h"
#include "NxTiming.h"
#if TARGET_OS_IOS
#define TRACE_START(v) uint64_t v=g3HitchStart()
#define TRACE_END(v,k,w,ok) g3HitchStage(v,k,w,ok)
#else
#define TRACE_START(v) ((void)0)
#define TRACE_END(...) ((void)0)
#endif
#include "PerfPhases.h"
#import <CommonCrypto/CommonDigest.h>
#import <CoreFoundation/CoreFoundation.h>
#import <fcntl.h>
#import <stdatomic.h>
#import <sys/sysctl.h>
#import <sys/stat.h>
#import <sys/file.h>
#import <mach-o/dyld.h>
#import <mach-o/loader.h>
#import <unistd.h>
#import <time.h>
#include "LiveRecord.h"
#import "LiveVariantFiles.h"

// Descriptions, not game code or compiled binaries. Limit both the local file
// and the number of records so a bad cache cannot cause unbounded startup work.
enum { G3MaxRecords = 512, G3MaxManifest = 2 * 1024 * 1024,
       G3PsoPendingMax = 2, G3VertexSlots = 31, G3ColorSlots = 8 };

static NSString *g3Digest(NSArray<NSData *> *parts) {
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    for (NSData *part in parts) {
        uint64_t size = part.length;
        CC_SHA256_Update(&ctx, &size, sizeof(size));
        const uint8_t *bytes = part.bytes;
        while (size) {
            CC_LONG count = (CC_LONG)MIN(size, (uint64_t)UINT32_MAX);
            CC_SHA256_Update(&ctx, bytes, count);
            bytes += count;
            size -= count;
        }
    }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(digest, &ctx);
    NSMutableString *hex = [NSMutableString stringWithCapacity:sizeof(digest) * 2];
    for (unsigned i = 0; i < sizeof(digest); i++) [hex appendFormat:@"%02x", digest[i]];
    return hex;
}

static NSData *g3Text(NSString *text) { return [text dataUsingEncoding:NSUTF8StringEncoding] ?: [NSData data]; }

// The paired image and serialization version need not change when the live
// translation code changes. The loader-verified build identity prevents using
// an old generated source under the same image after a host/app update.
static NSData *g3LiveExecutableBuild(void) {
    const struct mach_header_64 *h=(const struct mach_header_64 *)_dyld_get_image_header(0);
    if (!h || h->magic!=MH_MAGIC_64 || h->sizeofcmds>(1u<<20) || h->ncmds>4096) return nil;
    const uint8_t *p=(const uint8_t *)(h+1),*end=p+h->sizeofcmds;
    for (uint32_t i=0;i<h->ncmds;i++) {
        struct load_command c;
        if ((size_t)(end-p)<sizeof(c)) return nil;
        memcpy(&c,p,sizeof(c));
        if (c.cmdsize<sizeof(c) || c.cmdsize>(size_t)(end-p)) return nil;
        if (c.cmd==LC_UUID && c.cmdsize==sizeof(struct uuid_command)) {
            struct uuid_command u; memcpy(&u,p,sizeof(u));
            return [NSData dataWithBytes:u.uuid length:sizeof(u.uuid)];
        }
        p+=c.cmdsize;
    }
    return nil;
}

static BOOL g3String(id value, NSUInteger maxLength, BOOL identifier) {
    if (![value isKindOfClass:NSString.class]) return NO;
    NSString *s = value;
    NSData *bytes = [s dataUsingEncoding:NSUTF8StringEncoding];
    if (!bytes.length || bytes.length > maxLength) return NO;
    NSCharacterSet *bad = identifier ? [[NSCharacterSet characterSetWithCharactersInString:
        @"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_"] invertedSet] : NSCharacterSet.controlCharacterSet;
    return [s rangeOfCharacterFromSet:bad].location == NSNotFound;
}

// JSON numbers must be actual nonnegative integers, not floats, booleans,
// negative numbers, strings or huge values silently truncated by NSUInteger.
static BOOL g3Number(id value, uint64_t maximum) {
    if (![value isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)value) == CFBooleanGetTypeID() ||
        CFNumberIsFloatType((__bridge CFNumberRef)value)) return NO;
    NSNumber *n = value;
    return [n compare:@0] != NSOrderedAscending && [n compare:@(maximum)] != NSOrderedDescending;
}

static BOOL g3Array(id value, NSUInteger count) {
    return [value isKindOfClass:NSArray.class] && [value count] == count;
}

// Only formats used by this renderer are accepted from a manifest. New formats
// still work: the original descriptor is compiled directly on demand.
static BOOL g3ColorFormat(NSUInteger f) {
    switch (f) {
        case MTLPixelFormatInvalid:
        case MTLPixelFormatR8Unorm:
        case MTLPixelFormatR8Uint:
        case MTLPixelFormatR16Float:
        case MTLPixelFormatRG8Unorm:
        case MTLPixelFormatR32Float:
        case MTLPixelFormatRG16Float:
        case MTLPixelFormatRGBA8Unorm:
        case MTLPixelFormatRGBA8Unorm_sRGB:
        case MTLPixelFormatBGRA8Unorm:
        case MTLPixelFormatBGRA8Unorm_sRGB:
        case MTLPixelFormatRGB10A2Unorm:
        case MTLPixelFormatRG32Float:
        case MTLPixelFormatRGBA16Float:
        case MTLPixelFormatRGBA32Float:
            return YES;
        default: return NO;
    }
}

static BOOL g3VertexFormat(NSUInteger f) { return f <= 42 || (f >= 45 && f <= 55); }

static BOOL g3NoLinks(MTL4StaticLinkingDescriptor *links) {
    return !links.functionDescriptors.count && !links.privateFunctionDescriptors.count && !links.groups.count;
}

@implementation G3PsoExactKey {
    NSUInteger _fullHash;
}
- (instancetype)initWithData:(NSData *)data {
    if (!(self=[super init]) || !data.length || data.length>UINT32_MAX) return nil;
    _data=[data copy];
    // Foundation's NSData hash can give every descriptor sharing a long
    // prefix one bucket. Keep exact equality and mix all bounded key bytes.
    _fullHash=(NSUInteger)nvn_hm_hash(_data.bytes,(uint32_t)_data.length);
    return self;
}
- (NSUInteger)hash { return _fullHash; }
- (BOOL)isEqual:(id)obj {
    if (obj==self) return YES;
    if (![obj isMemberOfClass:G3PsoExactKey.class]) return NO;
    G3PsoExactKey *other=obj;
    return _fullHash==other->_fullHash && [_data isEqualToData:other->_data];
}
- (id)copyWithZone:(NSZone *)zone { (void)zone; return self; }
@end

@interface G3PipelineEntry : NSObject
@property(nonatomic, strong) NSCondition *condition;
@property(nonatomic, strong, nullable) id pipeline;
@property(nonatomic, strong, nullable) NSError *error;
@property(nonatomic) BOOL done;
// Protected by the owning cache lock. A demanded build can claim a
// queued descriptor before the utility worker gets it (nxnative 7385d9c7
// pso_pend_take); a worker with the old token must then do nothing.
@property(nonatomic) BOOL running, recent, failedSpeculation;
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
@property(nonatomic) BOOL startupTracked; // ownership follows the entry, not the speculative queue slot
#endif
@end
@implementation G3PipelineEntry
@end

#if TARGET_OS_OSX
// Device-native Metal binaries are never portable between Apple platforms.
static NSString *g3MacBinaryABI(id<MTLDevice> device) {
    if (!device.registryID || !device.name.length || !device.architecture.name.length) return nil;
    char build[128]={0};
    size_t length=sizeof(build);
    // Apple GPU Metal drivers ship with macOS. Bind to the exact Darwin OS
    // build, SDK/toolchain and descriptor ABI in addition to the shared
    // device/architecture/metallib identity and Metal's own compatibility check.
    if (sysctlbyname("kern.osversion",build,&length,NULL,0) || length<2 ||
        length>sizeof(build) || build[length-1]) return nil;
    return [NSString stringWithFormat:@"macOS-arm64-metal4-v1/SDK:%u/clang:%u/driverOS:%s",
        (unsigned)__MAC_OS_X_VERSION_MAX_ALLOWED,(unsigned)__apple_build_version__,build];
}
#endif

static char g3PsoWarmQueueKey;
static _Thread_local BOOL g3BundledPrewarm;

@implementation G3MetalPipelines {
    id<MTLDevice> _device;
    id<MTL4Compiler> _compiler;
    id<MTLLibrary> _guest, _supplement;
    NSSet<NSString *> *_guestNames, *_supplementNames;
    NSString *_identity;
    NSString *_liveScope;
    NSURL *_liveFolder;
    NSDictionary<NSString *,NSData *> *_liveInputs, *_liveWarmSources;
    NSMutableDictionary<NSString *,id<MTLLibrary>> *_liveBanks;
    NSMutableDictionary<NSString *,dispatch_group_t> *_liveBuilds;
    NSMapTable<id<MTLLibrary>,NSString *> *_liveNames;
    NSMutableSet<NSString *> *_acceptedLiveWrites;
    NSHashTable<id<MTLRenderPipelineState>> *_liveArchiveHits;
    NSMapTable<id<MTLRenderPipelineState>,NSString *> *_livePipelineKeys;
    NSURL *_manifestURL;
    NSData *_seedData;
    NSString *_seedShaderID;
    NSMutableOrderedSet<NSArray *> *_seedCapture;
    G3MetalArchive *_archive;
    // Successful compiler results only. Archive probes, reimports and
    // joins do not count. A failed capture retried directly counts once.
    atomic_uint _prepBuilt, _warmBuilt, _demandBuilt, _unkeyedBuilt;
    NSCondition *_lock;
    NSMutableDictionary<G3PsoExactKey *, G3PipelineEntry *> *_entries;
    NSMutableOrderedSet<G3PsoExactKey *> *_completed;
    NSMutableDictionary<NSString *, NSArray *> *_records;
    NSMutableArray<NSString *> *_recordOrder;
    dispatch_queue_t _warmQueue, _warmWorker, _ioQueue;
    dispatch_group_t _loaded, _warmJobs;
    dispatch_semaphore_t _warmSlots;
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    NSCondition *_startup;
    BOOL _startupPlanned, _startupCancelled;
    NSUInteger _startupDone, _startupTotal, _startupFailed;
    NSUInteger _startupArchiveDone,_startupArchiveTotal,_startupArchiveFailed;
    uint64_t _archiveObserverDeadline;
    BOOL _archivePreparationAbandoned; // protected by _lock; stop admitting after UI deadline
#endif
    BOOL _writeScheduled, _visible, _prewarmManifest, _cancelWarm;
    NSUInteger _runningDemand;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData supplementData:(NSData *)supplementData {
    NSURL *caches=[NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask].firstObject;
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
                       guestData:guestData supplementData:supplementData caches:caches documents:nil liveImageDigest:nil];
}
- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                         guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                     guestData:(NSData *)guestData supplementData:(NSData *)supplementData
               liveImageDigest:(NSData *)image {
    NSURL *caches=[NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask].firstObject;
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
                       guestData:guestData supplementData:supplementData caches:caches documents:nil liveImageDigest:image];
}

// Path injection for isolated host fixtures, not an environment/config knob.
- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                        caches:(NSURL *)caches documents:(NSURL *)documents {
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
                       guestData:guestData supplementData:supplementData caches:caches documents:documents liveImageDigest:nil];
}
- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                         guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                     guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                        caches:(NSURL *)caches documents:(NSURL *)documents liveImageDigest:(NSData *)image {
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
        guestData:guestData supplementData:supplementData caches:caches documents:documents
        liveImageDigest:image seedData:nil shaderID:nil];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                         guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                     guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                        caches:(NSURL *)caches documents:(NSURL *)documents liveImageDigest:(NSData *)image
                      seedData:(NSData *)seed shaderID:(NSString *)shaderID {
    caches=caches ?: [NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *privateFolder=[caches URLByAppendingPathComponent:@"GOW3Metal4" isDirectory:YES];
    NSURL *cacheParent=nil, *trust=nil, *url=nil, *archive=nil;
    NSString *macBinaryABI=nil;
    BOOL binary=g3PsoArchiveRequested(), prewarm=g3PsoManifestRequested();
    // Like nxnative, normal runtime records descriptors even when startup
    // prewarm is off. Unflagged tests/probes do not touch user persistence.
    BOOL storage=(binary || prewarm || g3PsoNormalPlay()) && [device supportsFamily:MTLGPUFamilyMetal4];
#if TARGET_OS_IOS
    if (storage) {
        cacheParent=documents ?: [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory
                                                                       inDomains:NSUserDomainMask].firstObject;
        trust=[privateFolder URLByAppendingPathComponent:@"pso-integrity" isDirectory:YES];
    }
#else
    (void)documents;
#if TARGET_OS_OSX
    if (storage) macBinaryABI=g3MacBinaryABI(device);
    if (macBinaryABI && privateFolder) {
        cacheParent=[privateFolder URLByAppendingPathComponent:@"mac-metal4-pso-v1" isDirectory:YES];
        trust=[cacheParent URLByAppendingPathComponent:@"integrity" isDirectory:YES];
    }
#endif
#endif
    // Both product entry points use the same bounded manifest and receipt-
    // verified archive layout. Only the root and compatibility policy differ.
    if (storage && trust && cacheParent) {
        NSURL *folder=[cacheParent URLByAppendingPathComponent:@"shader-cache" isDirectory:YES];
        url=[folder URLByAppendingPathComponent:@"pso_user.tsv"];
        if (binary) archive=[folder URLByAppendingPathComponent:@"pso_archive" isDirectory:YES];
    }
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
                       guestData:guestData supplementData:supplementData manifestURL:url
                archiveDirectory:archive trustedDirectory:trust macBinaryABI:macBinaryABI
                  prewarmManifest:prewarm liveImageDigest:image
                  liveFolder:[privateFolder URLByAppendingPathComponent:@"live-variants-v1" isDirectory:YES]
                      seedData:seed shaderID:shaderID];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                  manifestURL:(NSURL *)manifestURL {
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
                      guestData:guestData supplementData:supplementData manifestURL:manifestURL archiveDirectory:nil];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                  manifestURL:(NSURL *)manifestURL archiveDirectory:(NSURL *)archiveDirectory {
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement
                      guestData:guestData supplementData:supplementData manifestURL:manifestURL
               archiveDirectory:archiveDirectory trustedDirectory:nil];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                  manifestURL:(NSURL *)manifestURL archiveDirectory:(NSURL *)archiveDirectory
             trustedDirectory:(NSURL *)trustedDirectory {
    return [self initWithDevice:device compiler:compiler guest:guest supplement:supplement guestData:guestData
                  supplementData:supplementData manifestURL:manifestURL archiveDirectory:archiveDirectory
                trustedDirectory:trustedDirectory macBinaryABI:nil prewarmManifest:YES liveImageDigest:nil liveFolder:nil seedData:nil shaderID:nil];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest supplement:(id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData supplementData:(NSData *)supplementData
                  manifestURL:(NSURL *)manifestURL archiveDirectory:(NSURL *)archiveDirectory
             trustedDirectory:(NSURL *)trustedDirectory macBinaryABI:(NSString *)macBinaryABI
                 prewarmManifest:(BOOL)prewarmManifest liveImageDigest:(NSData *)liveImageDigest
                        liveFolder:(NSURL *)liveFolder
                      seedData:(NSData *)seed shaderID:(NSString *)shaderID {
    if (!(self = [super init])) return nil;
    _visible=trustedDirectory!=nil;
    _prewarmManifest=prewarmManifest;
    if (g3LiveHex(shaderID)) {
        _seedShaderID=[shaderID copy];
        if (seed.length<=G3MaxManifest) _seedData=[seed copy];
    }
    _device = device;
    _compiler = compiler;
    _guest = guest;
    _supplement = supplement;
    _guestNames = [NSSet setWithArray:guest.functionNames ?: @[]];
    _supplementNames = [NSSet setWithArray:supplement.functionNames ?: @[]];
    // A missing/empty identity must never make two shader libraries look alike.
    BOOL identityValid = device && compiler && guest && guestData.length &&
        ((!supplement && !supplementData) || (supplement && supplementData.length));
    NSString *machine = [NSString stringWithFormat:@"%@/%@/%llu/%@",
        device.name ?: @"", device.architecture.name ?: @"", device.registryID,
        NSProcessInfo.processInfo.operatingSystemVersionString];
    if (identityValid) {
        NSMutableArray *parts=[NSMutableArray arrayWithArray:@[g3Text(@"G3-Metal4-description-v1"),g3Text(machine),
                                                               g3Text([NSString stringWithFormat:@"aux-%u",G3_AUX_VERSION]),
                                                               guestData,supplementData ?: [NSData data]]];
        // Salt the entire Mac opt-in scope, including its descriptor index.
        // No extra scope retains iOS and ordinary Mac identities exactly.
        if (macBinaryABI) [parts addObject:g3Text(macBinaryABI)];
        _identity=g3Digest(parts);
    }
    _manifestURL = _identity && manifestURL.isFileURL && [manifestURL.pathExtension isEqual:@"tsv"] ? manifestURL : nil;
    if (_seedShaderID && _manifestURL && g3PsoRequested("G3_PSO_CAPTURE_SEED") && getenv("G3_PSO_CAPTURE_SEED"))
        _seedCapture=[NSMutableOrderedSet orderedSet];
    if (_identity && archiveDirectory.isFileURL) {
        NSString *archiveIdentity=g3Digest(@[g3Text(@"GOW3-CUSA01740-Metal4-exact-archive-v1"),g3Text(_identity)]);
        _archive=[[G3MetalArchive alloc] initWithDevice:device root:archiveDirectory identity:archiveIdentity
                                     trustedDirectory:trustedDirectory privateMacScope:macBinaryABI!=nil];
    }
    if (_archive && [liveImageDigest isKindOfClass:NSData.class] && liveImageDigest.length==32 && liveFolder.isFileURL) {
        char driver[128]={0}; size_t bytes=sizeof(driver);
        NSData *build=g3LiveExecutableBuild();
        if (build && !sysctlbyname("kern.osversion",driver,&bytes,NULL,0) &&
            bytes>=2 && bytes<=sizeof(driver) && !driver[bytes-1]) {
#if TARGET_OS_IOS
            const unsigned sdk=__IPHONE_OS_VERSION_MAX_ALLOWED;
#else
            const unsigned sdk=__MAC_OS_X_VERSION_MAX_ALLOWED;
#endif
            NSString *abi=[NSString stringWithFormat:@"Metal4-precise-safe-v1/%u/%u/%s",
                sdk,(unsigned)__apple_build_version__,driver];
            _liveScope=g3Digest(@[g3Text(@"G3-GNM-validated-live-v2"),g3Text(_identity),g3Text(abi),liveImageDigest,build]);
            _liveFolder=liveFolder;
            _liveBanks=[NSMutableDictionary dictionary];
            _liveBuilds=[NSMutableDictionary dictionary];
            _liveNames=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsObjectPointerPersonality|NSPointerFunctionsWeakMemory
                                            valueOptions:NSPointerFunctionsStrongMemory];
            _acceptedLiveWrites=[NSMutableSet set];
            _liveArchiveHits=[NSHashTable hashTableWithOptions:NSPointerFunctionsWeakMemory|NSPointerFunctionsObjectPointerPersonality];
            _livePipelineKeys=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsWeakMemory|NSPointerFunctionsObjectPointerPersonality
                                                  valueOptions:NSPointerFunctionsStrongMemory];
            _liveInputs=[self readLiveVariants];
        }
    }
    _lock = [NSCondition new];
    _entries = [NSMutableDictionary dictionary];
    _completed=[NSMutableOrderedSet orderedSet];
    _records = [NSMutableDictionary dictionary];
    _recordOrder = [NSMutableArray array];
    _warmQueue = dispatch_queue_create("org.gow3.metal4.pipelines.warm",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    _warmWorker=dispatch_queue_create("org.gow3.metal4.pipelines.speculation",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_queue_set_specific(_warmWorker,&g3PsoWarmQueueKey,&g3PsoWarmQueueKey,NULL);
    _warmSlots=dispatch_semaphore_create(G3PsoPendingMax);
    _warmJobs=dispatch_group_create();
    _ioQueue = dispatch_queue_create("org.gow3.metal4.pipelines.manifest", DISPATCH_QUEUE_SERIAL);
    _loaded = dispatch_group_create();
    dispatch_group_enter(_loaded);
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    _startup=[NSCondition new];
#endif
    dispatch_async(_warmQueue, ^{ @autoreleasepool { [self loadAndPrewarm]; } });
    return self;
}

- (BOOL)acceptsLiveVariants { return _liveScope!=nil; }
- (NSString *)liveRecordName:(NSData *)record {
    return [@"g3_live_" stringByAppendingString:g3Digest(@[g3Text(_liveScope),record])];
}

// The symbol is itself part of the Metal compiler input. On Mac, identical
// MSL must stay byte-identical across app relinks and fresh GCN serializations.
// Only the library is shared. Each binding record still needs its own scoped
// file, program check, specialization compatibility check and resource bind.
- (NSString *)liveEntry:(NSData *)record shape:(G3LiveRecordView)shape {
#if TARGET_OS_OSX
    NSData *source=[NSData dataWithBytes:shape.source length:shape.sourceBytes];
    NSString *stage=shape.vertex ? @"G3-Mac-vs-v1" : @"G3-Mac-ps-v1";
    return [@"g3_live_" stringByAppendingString:g3Digest(@[g3Text(stage),source])];
#else
    return [self liveRecordName:record];
#endif
}
- (NSDictionary<NSString *,NSData *> *)readLiveVariants {
    NSMutableDictionary *result=[NSMutableDictionary dictionary];
    NSMutableDictionary *sources=[NSMutableDictionary dictionary];
    int fd=g3VariantFolder(_liveFolder,NO);
    size_t total=0;
    for (NSString *file in g3VariantNames(fd)) {
        if (![file hasPrefix:_liveScope] || result.count>=G3LiveDiskRecords) continue;
        NSData *record=g3VariantRead(fd,file);
        G3LiveRecordView shape;
        if (record.length>G3LiveRecordMemoryLimit-total ||
            !g3ParseLiveRecord(record.bytes,record.length,&shape)) continue;
        NSString *name=[self liveRecordName:record];
        if (![[name substringFromIndex:8] isEqual:[file substringWithRange:NSMakeRange(65,64)]]) continue;
        sources[[self liveEntry:record shape:shape]]=record;
        result[name]=record; total+=record.length;
    }
    if (fd>=0) close(fd);
    _liveWarmSources=[sources copy];
    return result;
}
- (NSArray<NSData *> *)acceptedLiveVariantRecords { return _liveInputs.allValues ?: @[]; }

- (id<MTLLibrary>)liveVariantLibraryForRecord:(NSData *)record entryName:(NSString **)entryName {
    G3LiveRecordView shape;
    if (!_liveScope || record.length>G3LiveDiskFile || !g3ParseLiveRecord(record.bytes,record.length,&shape)) return nil;
    NSString *name=[self liveEntry:record shape:shape];
    dispatch_group_t future=nil;
    BOOL build=NO;
    id<MTLLibrary> lib=nil;
    @synchronized(_liveBanks) {
        lib=_liveBanks[name];
        if (!lib) {
            future=_liveBuilds[name];
            if (!future && _liveBanks.count+_liveBuilds.count<G3LiveDiskRecords) {
                future=dispatch_group_create();
                dispatch_group_enter(future);
                _liveBuilds[name]=future;
                build=YES;
            }
        }
    }
    if (!lib && future) {
        if (!build) {
            // The same exact immutable live library has one publisher.
            // Unrelated draws never wait for this compiler under a bank lock.
            dispatch_group_wait(future,DISPATCH_TIME_FOREVER);
            @synchronized(_liveBanks) { lib=_liveBanks[name]; }
        } else {
            BOOL demand=!dispatch_get_specific(&g3PsoWarmQueueKey);
            if (demand) [self beginUnkeyedDemand];
            NSString *source=[[NSString alloc] initWithBytes:shape.source length:shape.sourceBytes encoding:NSUTF8StringEncoding];
            NSRegularExpression *entry=[NSRegularExpression regularExpressionWithPattern:@"\\bg3_live\\b" options:0 error:nil];
            if (source && [entry numberOfMatchesInString:source options:0 range:NSMakeRange(0,source.length)]==1) {
                MTL4LibraryDescriptor *d=[MTL4LibraryDescriptor new];
                d.source=[entry stringByReplacingMatchesInString:source options:0 range:NSMakeRange(0,source.length) withTemplate:name];
                MTLCompileOptions *o=[MTLCompileOptions new];
                o.languageVersion=MTLLanguageVersion4_0;
                o.mathMode=MTLMathModeSafe;
                o.mathFloatingPointFunctions=MTLMathFloatingPointFunctionsPrecise;
                d.options=o;
                lib=[_compiler newLibraryWithDescriptor:d error:nil];
                id<MTLFunction> fn=[lib newFunctionWithName:name];
                if (!fn || fn.functionType!=(shape.vertex ? MTLFunctionTypeVertex : MTLFunctionTypeFragment)) lib=nil;
            }
            @synchronized(_liveBanks) {
                if (lib) {
                    _liveBanks[name]=lib;
                    [_liveNames setObject:name forKey:lib];
                }
                [_liveBuilds removeObjectForKey:name];
                dispatch_group_leave(future);
            }
            if (demand) [self endUnkeyedDemand];
            if (lib && getenv("G3_LIVE_PSO_TRACE")) {
#if TARGET_OS_IOS
                g3_mobile_log("live-library from-source entry=%s",name.UTF8String);
#else
                fprintf(stderr,"live-library from-source entry=%s\n",name.UTF8String);
#endif
            }
        }
    }
    if (lib && entryName) *entryName=name;
    return lib;
}
- (void)rememberAcceptedLiveVariant:(NSData *)record {
    G3LiveRecordView shape;
    if (!_liveScope || !g3ParseLiveRecord(record.bytes,record.length,&shape)) return;
    NSString *name=[self liveRecordName:record];
    NSString *entry=[self liveEntry:record shape:shape];
    @synchronized(_liveBanks) {
        if (!_liveBanks[entry] || _liveInputs[name] || [_acceptedLiveWrites containsObject:name] ||
            _acceptedLiveWrites.count>=G3LiveDiskRecords) return;
        [_acceptedLiveWrites addObject:name];
    }
    NSString *file=[NSString stringWithFormat:@"%@-%@.g3v",_liveScope,[name substringFromIndex:8]];
    dispatch_async(_ioQueue,^{ @autoreleasepool {
        g3VariantWrite(self->_liveFolder,file,record);
    }});
}
- (BOOL)liveArchiveProducedPipeline:(id<MTLRenderPipelineState>)pipeline {
    @synchronized(_liveArchiveHits) { return [_liveArchiveHits containsObject:pipeline]; }
}
- (NSString *)exactLivePipelineKey:(id<MTLRenderPipelineState>)pipeline {
    @synchronized(_liveArchiveHits) { return [_livePipelineKeys objectForKey:pipeline]; }
}

// Function descriptors with constants or linked functions deliberately take
// the direct path: Metal does not expose enough public data to serialize them.
- (NSArray *)functionInfo:(MTL4FunctionDescriptor *)descriptor {
    if (![descriptor isKindOfClass:MTL4LibraryFunctionDescriptor.class]) return nil;
    MTL4LibraryFunctionDescriptor *f = (id)descriptor;
    if (!f.library || !g3String(f.name, 128, YES)) return nil;
    if (f.library == _guest && [_guestNames containsObject:f.name]) return @[@0, f.name];
    if (f.library == _supplement && [_supplementNames containsObject:f.name]) return @[@1, f.name];
    @synchronized(_liveBanks) {
        NSString *name=[_liveNames objectForKey:f.library];
        return name && [name isEqual:f.name] ? @[@2,name] : nil;
    }
}

// A compact, deterministic description of all exposed render pipeline state in
// this renderer. Keep version in identity in sync with changes to this format.
- (NSArray *)encode:(MTL4RenderPipelineDescriptor *)d {
    if (!_identity || ![d isMemberOfClass:MTL4RenderPipelineDescriptor.class] || d.label ||
        !g3NoLinks(d.vertexStaticLinkingDescriptor) || !g3NoLinks(d.fragmentStaticLinkingDescriptor) ||
        d.supportVertexBinaryLinking || d.supportFragmentBinaryLinking) return nil;
    NSArray *v = [self functionInfo:d.vertexFunctionDescriptor];
    NSArray *f = [self functionInfo:d.fragmentFunctionDescriptor];
    if (!v || !f) return nil;
    MTL4PipelineOptions *o = d.options;
    NSArray *misc = @[@(d.rasterSampleCount), @(d.alphaToCoverageState), @(d.alphaToOneState),
        @((NSUInteger)d.rasterizationEnabled), @(d.maxVertexAmplificationCount), @(d.inputPrimitiveTopology),
        @(d.colorAttachmentMappingState), @(d.supportIndirectCommandBuffers), @((NSUInteger)(o != nil)),
        @(o.shaderReflection), @(o.shaderValidation), @((NSUInteger)(d.vertexDescriptor != nil))];
    NSMutableArray *colors = [NSMutableArray arrayWithCapacity:G3ColorSlots];
    for (NSUInteger i = 0; i < G3ColorSlots; i++) {
        MTL4RenderPipelineColorAttachmentDescriptor *a = d.colorAttachments[i];
        [colors addObject:@[@(a.pixelFormat), @(a.blendingState), @(a.sourceRGBBlendFactor),
            @(a.destinationRGBBlendFactor), @(a.rgbBlendOperation), @(a.sourceAlphaBlendFactor),
            @(a.destinationAlphaBlendFactor), @(a.alphaBlendOperation), @(a.writeMask)]];
    }
    NSMutableArray *attributes = [NSMutableArray array], *layouts = [NSMutableArray array];
    if (d.vertexDescriptor) {
        for (NSUInteger i = 0; i < G3VertexSlots; i++) {
            MTLVertexAttributeDescriptor *a = d.vertexDescriptor.attributes[i];
            MTLVertexBufferLayoutDescriptor *l = d.vertexDescriptor.layouts[i];
            [attributes addObject:@[@(a.format), @(a.offset), @(a.bufferIndex)]];
            [layouts addObject:@[@(l.stride), @(l.stepFunction), @(l.stepRate)]];
        }
    }
    NSArray *result = @[v, f, misc, colors, attributes, layouts];
    // The same strict checks apply to caller-provided and persisted values.
    return [self validDescription:result] ? result : nil;
}

- (BOOL)validFunction:(id)value {
    if (!g3Array(value, 2) || !g3Number(value[0], 2) || !g3String(value[1], 128, YES)) return NO;
    NSUInteger bank=[value[0] unsignedIntegerValue];
    if (bank==0) return [_guestNames containsObject:value[1]];
    if (bank==1) return [_supplementNames containsObject:value[1]];
    @synchronized(_liveBanks) { return _liveWarmSources[value[1]] || _liveBanks[value[1]]; }
}

- (BOOL)validDescription:(id)value {
    if (!g3Array(value, 6) || ![self validFunction:value[0]] || ![self validFunction:value[1]]) return NO;
    NSArray *m = value[2], *colors = value[3], *attributes = value[4], *layouts = value[5];
    if (!g3Array(m, 12) || !g3Array(colors, G3ColorSlots)) return NO;
    const uint64_t limits[] = {16, 1, 1, 1, 16, 3, 1, 1, 1, 3, 2, 1};
    for (NSUInteger i = 0; i < 12; i++) if (!g3Number(m[i], limits[i])) return NO;
    NSUInteger samples = [m[0] unsignedIntegerValue];
    if (!(samples == 1 || samples == 2 || samples == 4 || samples == 8 || samples == 16)) return NO;
    if (![m[8] boolValue] && ([m[9] unsignedIntegerValue] || [m[10] unsignedIntegerValue])) return NO;
    for (id color in colors) {
        if (!g3Array(color, 9)) return NO;
        const uint64_t max[] = {1024, 2, 19, 19, 5, 19, 19, 5, 15};
        for (NSUInteger i = 0; i < 9; i++) if (!g3Number(color[i], max[i])) return NO;
        if (!g3ColorFormat([color[0] unsignedIntegerValue])) return NO;
    }
    NSUInteger n = [m[11] boolValue] ? G3VertexSlots : 0;
    if (!g3Array(attributes, n) || !g3Array(layouts, n)) return NO;
    for (NSUInteger i = 0; i < n; i++) {
        id a = attributes[i], l = layouts[i];
        if (!g3Array(a, 3) || !g3Array(l, 3) || !g3Number(a[0], 55) ||
            !g3VertexFormat([a[0] unsignedIntegerValue]) || !g3Number(a[1], 2048) ||
            !g3Number(a[2], G3VertexSlots - 1) || !g3Number(l[0], 2048) ||
            !g3Number(l[1], 4) || !g3Number(l[2], 65535)) return NO;
    }
    return YES;
}

- (MTL4LibraryFunctionDescriptor *)makeFunction:(NSArray *)info {
    MTL4LibraryFunctionDescriptor *f = [MTL4LibraryFunctionDescriptor new];
    NSUInteger bank=[info[0] unsignedIntegerValue];
    if (bank<2) f.library=bank==0 ? _guest : _supplement;
    else {
        @synchronized(_liveBanks) { f.library=_liveBanks[info[1]]; }
        if (!f.library) f.library=[self liveVariantLibraryForRecord:_liveWarmSources[info[1]] entryName:NULL];
    }
    f.name = info[1];
    return f;
}

- (MTL4RenderPipelineDescriptor *)decode:(NSArray *)value {
    if (![self validDescription:value]) return nil;
    NSArray *m = value[2], *colors = value[3], *attributes = value[4], *layouts = value[5];
    MTL4RenderPipelineDescriptor *d = [MTL4RenderPipelineDescriptor new];
    d.vertexFunctionDescriptor = [self makeFunction:value[0]];
    d.fragmentFunctionDescriptor = [self makeFunction:value[1]];
    d.rasterSampleCount = [m[0] unsignedIntegerValue];
    d.alphaToCoverageState = [m[1] unsignedIntegerValue];
    d.alphaToOneState = [m[2] unsignedIntegerValue];
    d.rasterizationEnabled = [m[3] boolValue];
    d.maxVertexAmplificationCount = [m[4] unsignedIntegerValue];
    d.inputPrimitiveTopology = [m[5] unsignedIntegerValue];
    d.colorAttachmentMappingState = [m[6] unsignedIntegerValue];
    d.supportIndirectCommandBuffers = [m[7] unsignedIntegerValue];
    if ([m[8] boolValue]) {
        MTL4PipelineOptions *o = [MTL4PipelineOptions new];
        o.shaderReflection = [m[9] unsignedIntegerValue];
        o.shaderValidation = [m[10] unsignedIntegerValue];
        d.options = o;
    }
    for (NSUInteger i = 0; i < G3ColorSlots; i++) {
        NSArray *c = colors[i]; MTL4RenderPipelineColorAttachmentDescriptor *a = d.colorAttachments[i];
        a.pixelFormat = [c[0] unsignedIntegerValue]; a.blendingState = [c[1] unsignedIntegerValue];
        a.sourceRGBBlendFactor = [c[2] unsignedIntegerValue]; a.destinationRGBBlendFactor = [c[3] unsignedIntegerValue];
        a.rgbBlendOperation = [c[4] unsignedIntegerValue]; a.sourceAlphaBlendFactor = [c[5] unsignedIntegerValue];
        a.destinationAlphaBlendFactor = [c[6] unsignedIntegerValue]; a.alphaBlendOperation = [c[7] unsignedIntegerValue];
        a.writeMask = [c[8] unsignedIntegerValue];
    }
    if ([m[11] boolValue]) {
        MTLVertexDescriptor *v = [MTLVertexDescriptor new];
        for (NSUInteger i = 0; i < G3VertexSlots; i++) {
            NSArray *a = attributes[i], *l = layouts[i];
            v.attributes[i].format = [a[0] unsignedIntegerValue]; v.attributes[i].offset = [a[1] unsignedIntegerValue];
            v.attributes[i].bufferIndex = [a[2] unsignedIntegerValue]; v.layouts[i].stride = [l[0] unsignedIntegerValue];
            v.layouts[i].stepFunction = [l[1] unsignedIntegerValue]; v.layouts[i].stepRate = [l[2] unsignedIntegerValue];
        }
        d.vertexDescriptor = v;
    }
    return [[self encode:d] isEqual:value] ? d : nil;
}

// The GNM compute callsites request plain library entry points. Reject any
// extra configuration so another caller cannot alias a different pipeline.
- (NSArray *)encodeCompute:(MTL4ComputePipelineDescriptor *)d {
    if (!_identity || ![d isMemberOfClass:MTL4ComputePipelineDescriptor.class] || d.label || d.options ||
        d.supportBinaryLinking || !g3NoLinks(d.staticLinkingDescriptor)) return nil;
    MTL4ComputePipelineDescriptor *plain=[MTL4ComputePipelineDescriptor new];
    MTLSize a=d.requiredThreadsPerThreadgroup,b=plain.requiredThreadsPerThreadgroup;
    if (d.threadGroupSizeIsMultipleOfThreadExecutionWidth!=plain.threadGroupSizeIsMultipleOfThreadExecutionWidth ||
        d.maxTotalThreadsPerThreadgroup!=plain.maxTotalThreadsPerThreadgroup ||
        a.width!=b.width || a.height!=b.height || a.depth!=b.depth ||
        d.supportIndirectCommandBuffers!=plain.supportIndirectCommandBuffers) return nil;
    // Test for the ObjC accessors directly. Clang's generic @available
    // runtime helper imports dlsym on iOS; the static play package rejects it.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability-new"
    if (([d respondsToSelector:@selector(forwardProgressUsage)] &&
         d.forwardProgressUsage!=plain.forwardProgressUsage) ||
        ([d respondsToSelector:@selector(contentionRelief)] &&
         d.contentionRelief!=plain.contentionRelief) ||
        ([d respondsToSelector:@selector(optimizeForPersistentKernel)] &&
         d.optimizeForPersistentKernel!=plain.optimizeForPersistentKernel)) return nil;
#pragma clang diagnostic pop
    NSArray *f=[self functionInfo:d.computeFunctionDescriptor];
    return f && [f[0] unsignedIntegerValue]<2 ? @[@"C",f] : nil;
}

- (MTL4ComputePipelineDescriptor *)decodeCompute:(NSArray *)value {
    if (!g3Array(value,2) || ![value[0] isEqual:@"C"] || ![self validFunction:value[1]] ||
        [value[1][0] unsignedIntegerValue]>=2) return nil;
    MTL4ComputePipelineDescriptor *d=[MTL4ComputePipelineDescriptor new];
    d.computeFunctionDescriptor=[self makeFunction:value[1]];
    return [[self encodeCompute:d] isEqual:value] ? d : nil;
}

- (NSData *)descriptorKey:(NSString *)key description:(NSArray *)description {
    if (!g3String(key, 256, NO) || !description) return nil;
    return [NSJSONSerialization dataWithJSONObject:@[key, description] options:0 error:nil];
}

- (NSString *)cacheKey:(NSString *)key description:(NSArray *)description {
    NSData *data=[self descriptorKey:key description:description];
    return data ? g3Digest(@[data]) : nil;
}

- (void)remember:(NSArray *)record key:(NSString *)cacheKey {
    // Caller holds _lock. Keep the most recently successful unique descriptors.
    if (!_manifestURL) return;
    if (_records[cacheKey]) [_recordOrder removeObject:cacheKey];
    _records[cacheKey] = record;
    [_recordOrder addObject:cacheKey];
    while (_recordOrder.count > G3MaxRecords) {
        NSString *old = _recordOrder.firstObject;
        [_recordOrder removeObjectAtIndex:0];
        [_records removeObjectForKey:old];
    }
    if (!_manifestURL || _writeScheduled) return;
    _writeScheduled = YES;
    dispatch_async(_ioQueue, ^{ [self writeManifest]; });
}

- (int)openManifestFolder:(BOOL)create {
    if (!_manifestURL) return -1;
    NSURL *folder=_manifestURL.URLByDeletingLastPathComponent;
    if (_visible) {
        if (create) {
            // The platform cache parent is known. The shader-cache leaf is
            // opened with no-follow by the same guard used for the archive.
            if (![NSFileManager.defaultManager createDirectoryAtURL:folder.URLByDeletingLastPathComponent
                 withIntermediateDirectories:YES attributes:nil error:nil]) return -1;
        }
        return g3OpenShaderCacheFolder(folder,NO,create);
    }
    // Explicit fixture/custom location; still reject final symlinks.
    if (create && ![NSFileManager.defaultManager createDirectoryAtURL:folder
                    withIntermediateDirectories:YES attributes:nil error:nil]) return -1;
    return open(folder.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}

- (NSArray *)readRowsAt:(int)folder {
    if (folder<0) return @[];
    int fd=openat(folder,_manifestURL.lastPathComponent.fileSystemRepresentation,
                  O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return @[];
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_nlink!=1 ||
        st.st_size<=0 || st.st_size>G3MaxManifest) { close(fd); return @[]; }
    NSMutableData *data=[NSMutableData dataWithLength:(NSUInteger)st.st_size];
    size_t done=0;
    while (done<data.length) {
        ssize_t n=read(fd,(uint8_t *)data.mutableBytes+done,data.length-done);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { close(fd); return @[]; }
        done+=(size_t)n;
    }
    close(fd);
    return [self rowsFromData:data header:[NSString stringWithFormat:@"# GOW3-PSO-1\t%@\n",_identity]];
}

- (NSArray *)rowsFromData:(NSData *)data header:(NSString *)header {
    NSString *text=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (![text hasPrefix:header]) return @[];
    NSMutableArray *rows=[NSMutableArray array];
    for (NSString *line in [text componentsSeparatedByString:@"\n"]) {
        BOOL compute=[line hasPrefix:@"C\t"];
        if (!compute && ![line hasPrefix:@"R\t"]) continue;
        if (rows.count==G3MaxRecords) break;
        NSData *json=[[line substringFromIndex:2] dataUsingEncoding:NSUTF8StringEncoding];
        id row=[NSJSONSerialization JSONObjectWithData:json options:0 error:nil];
        if (g3Array(row,compute ? 3 : 2) && (!compute || [row[2] isEqual:@"C"])) [rows addObject:row];
    }
    return rows;
}

- (void)writeManifest {
    dispatch_group_wait(_loaded, DISPATCH_TIME_FOREVER);
    [_lock lock];
    NSArray *recent=[_records objectsForKeys:_recordOrder notFoundMarker:@[]];
    NSArray *capture=_seedCapture.array;
    _writeScheduled=NO;
    [_lock unlock];
    int folder=[self openManifestFolder:YES];
    if (folder<0) return;
    // A separate manifest writer lease. It never opens the Metal archive
    // or its receipts, and avoids replacing another process's TSV addition.
    int lease=openat(folder,".pso-manifest-lease",O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600);
    struct stat st;
    if (lease<0 || fstat(lease,&st) || !S_ISREG(st.st_mode) || st.st_nlink!=1 || flock(lease,LOCK_EX|LOCK_NB)) {
        if (lease>=0) close(lease);
        close(folder);
        return;
    }
    // Even without prewarm, merge on write so undispatched previous rows
    // survive. This read does not launch a compiler task.
    NSMutableDictionary<NSString *,NSArray *> *merged=[NSMutableDictionary dictionary];
    NSMutableOrderedSet<NSString *> *order=[NSMutableOrderedSet orderedSet];
    for (NSArray *rows in @[[self readRowsAt:folder],recent]) for (id row in rows) {
        if ((!g3Array(row,2) && !g3Array(row,3)) || !g3String(row[0],256,NO)) continue;
        NSString *key=[self cacheKey:row[0] description:row[1]];
        if (!key) continue;
        [order removeObject:key]; [order addObject:key]; merged[key]=row;
    }
    NSMutableString *text=[NSMutableString stringWithFormat:@"# GOW3-PSO-1\t%@\n",_identity];
    for (NSUInteger i=order.count>G3MaxRecords ? order.count-G3MaxRecords : 0; i<order.count; ++i) {
        NSArray *row=merged[order[i]];
        NSData *json=[NSJSONSerialization dataWithJSONObject:row options:0 error:nil];
        NSString *line=[[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
        if (line) [text appendFormat:@"%@\t%@\n",row.count==3 ? @"C" : @"R",line];
    }
    NSData *data=[text dataUsingEncoding:NSUTF8StringEncoding];
    if (data.length && data.length<=G3MaxManifest) g3WriteCacheData(folder,_manifestURL.lastPathComponent,data);
    if (capture.count) {
        NSMutableString *out=[NSMutableString stringWithFormat:@"# GOW3-PSO-CAPTURE-1\t%@\n",_seedShaderID];
        for (NSArray *row in capture) {
            NSData *json=[NSJSONSerialization dataWithJSONObject:row options:0 error:nil];
            NSString *line=[[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
            if (line) [out appendFormat:@"%@\t%@\n",row.count==3 ? @"C" : @"R",line];
        }
        NSData *payload=g3Text(out);
        if (payload.length<=G3MaxManifest) g3WriteCacheData(folder,@"pso_seed_capture.tsv",payload);
    }
    close(lease);
    close(folder);
}

// Bundled seeds are portable recipes for the two immutable banks only.
// Resolve the actual Metal export and stage before using the shared decoder.
- (BOOL)validBundledRecipe:(NSArray *)value compute:(BOOL)compute {
    if (!(compute ? g3Array(value,2) && [value[0] isEqual:@"C"] : g3Array(value,6))) return NO;
    NSArray *functions=compute ? @[value[1]] : @[value[0],value[1]];
    for (NSUInteger i=0;i<functions.count;i++) {
        NSArray *fn=functions[i];
        if (!g3Array(fn,2) || !g3Number(fn[0],1) || !g3String(fn[1],128,YES)) return NO;
        id<MTLLibrary> lib=[fn[0] unsignedIntegerValue]==0 ? _guest : _supplement;
        id<MTLFunction> f=[lib newFunctionWithName:fn[1]];
        MTLFunctionType stage=compute ? MTLFunctionTypeKernel : i==0 ? MTLFunctionTypeVertex : MTLFunctionTypeFragment;
        if (!f || f.functionType!=stage) return NO;
    }
    return YES;
}

// Caller holds _lock. Never promote retained user TSV rows or tasks
// only compiled by prewarm; the capture reflects demand from this run.
- (void)captureRecipe:(NSArray *)row {
    if (!_seedCapture || _seedCapture.count>=G3MaxRecords ||
        dispatch_get_specific(&g3PsoWarmQueueKey) || [_seedCapture containsObject:row]) return;
    BOOL compute=row.count==3;
    NSArray *d=row[1];
    if ([d[compute ? 1 : 0][0] unsignedIntegerValue]>=2 ||
        (!compute && [d[1][0] unsignedIntegerValue]>=2)) return;
    [_seedCapture addObject:row];
    if (!_writeScheduled) {
        _writeScheduled=YES;
        dispatch_async(_ioQueue, ^{ [self writeManifest]; });
    }
}

// The expansion is independent of user rows. Select signed seed lines by
// their exact reviewed portable byte identity, not by a shader name.
- (NSArray *)archiveExpansion {
    if (!_archive || ![_seedShaderID isEqual:@G3_ARCHIVE_PLAN_SHADER_ID] || !_seedData.length) return @[];
    NSString *header=[NSString stringWithFormat:@"# GOW3-PSO-SEED-1\t%@\n",_seedShaderID];
    NSString *text=[[NSString alloc] initWithData:_seedData encoding:NSUTF8StringEncoding];
    if (![text hasPrefix:header]) return @[];
    NSMutableSet *expected=[NSMutableSet set];
    for (unsigned i=0;i<sizeof(g3ArchivePlanRows)/sizeof(*g3ArchivePlanRows);i++)
        [expected addObject:@(g3ArchivePlanRows[i])];
    NSMutableArray *rows=[NSMutableArray array];
    for (NSString *line in [text componentsSeparatedByString:@"\n"]) {
        if (!expected.count) break;
        if (![line hasPrefix:@"R\t"] && ![line hasPrefix:@"C\t"]) continue;
        NSData *raw=[line dataUsingEncoding:NSUTF8StringEncoding];
        uint8_t digest[CC_SHA256_DIGEST_LENGTH];
        CC_SHA256(raw.bytes,(CC_LONG)raw.length,digest);
        char hex[65];
        static const char digits[]="0123456789abcdef";
        for(unsigned i=0;i<sizeof(digest);++i) { hex[i*2]=digits[digest[i]>>4]; hex[i*2+1]=digits[digest[i]&15]; }
        hex[64]=0;
        NSString *key=@(hex);
        if (![expected containsObject:key]) continue;
        NSString *one=[NSString stringWithFormat:@"%@%@\n",header,line];
        NSArray *recipe=[self rowsFromData:[one dataUsingEncoding:NSUTF8StringEncoding] header:header];
        if (recipe.count!=1) return @[];
        [rows addObject:recipe.firstObject];
        [expected removeObject:key];
    }
    return expected.count ? @[] : rows; // never complete a partial/changed plan
}
- (id)archiveDescriptor:(NSArray *)row {
    const BOOL compute=row.count==3;
    if (![self validBundledRecipe:row[1] compute:compute]) return nil;
    return compute ? (id)[self decodeCompute:row[1]] : (id)[self decode:row[1]];
}
// A short, irreversible admission immediately before each optional native
// operation. The observer never waits for Metal or an archive lock.
- (BOOL)admitOfflineArchiveUntil:(uint64_t)stop step:(unsigned)step {
    (void)step;
    [_lock lock];
    const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    BOOL ready=!_cancelWarm && now<stop;
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    ready=ready && !_archivePreparationAbandoned && (!_archiveObserverDeadline || now<_archiveObserverDeadline);
#endif
    [_lock unlock];
    return ready;
}
- (BOOL)archiveHasRecipe:(NSArray *)row descriptor:(id)descriptor admit:(BOOL (^)(void))admit {
    if (!descriptor || !admit()) return NO;
    return row.count==3 ? [_archive compute:descriptor admit:admit]!=nil : [_archive render:descriptor admit:admit]!=nil;
}
// One bounded batch from immutable reviewed descriptors: no live residency,
// user manifest, or accepted runtime source capture.
- (void)prepareOfflineArchiveRows:(NSArray *)rows {
    if (!rows.count || !_archive) return;
    const uint64_t stop=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)+8*NSEC_PER_SEC;
    BOOL (^admit)(void)=^{ return [self admitOfflineArchiveUntil:stop step:1]; };
    BOOL (^verify)(void)=^{ return [self admitOfflineArchiveUntil:stop step:3]; };
    [_archive waitUntilLoaded];
    NSMutableArray *missing=[NSMutableArray array];
    for (NSArray *row in rows) @autoreleasepool {
        if (!admit()) break;
        id descriptor=[self archiveDescriptor:row];
        if ([self archiveHasRecipe:row descriptor:descriptor admit:admit]) continue;
        if (!admit()) break;
        [missing addObject:row];
    }
    if (!missing.count) return;
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    [_startup lock]; _startupArchiveTotal=missing.count; [_startup broadcast]; [_startup unlock];
#endif
    for (NSArray *row in missing) @autoreleasepool {
        if (!admit()) break;
        id descriptor=[self archiveDescriptor:row];
        if (!admit()) break;
        G3ArchiveEpoch *epoch=descriptor ? [_archive beginCapture] : nil;
        if (!epoch) continue;
        if (![self admitOfflineArchiveUntil:stop step:2]) { [_archive finishCapture:epoch success:NO]; break; }
        const BOOL success=row.count==3 ?
            [epoch.compiler newComputePipelineStateWithDescriptor:descriptor compilerTaskOptions:nil error:nil]!=nil :
            [epoch.compiler newRenderPipelineStateWithDescriptor:descriptor compilerTaskOptions:nil error:nil]!=nil;
        if (success) atomic_fetch_add_explicit(&_prepBuilt,1,memory_order_relaxed);
        [_archive finishCapture:epoch success:success];
    }
    const BOOL published=admit() && [_archive flushPreparationUntil:dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)];
    NSUInteger verified=0,done=0;
    for (NSArray *row in missing) @autoreleasepool {
        if (!published || !admit()) break;
        id descriptor=[self archiveDescriptor:row];
        BOOL ready=[self archiveHasRecipe:row descriptor:descriptor admit:verify];
        if (!ready && !admit()) break; // unresolved, not a proven archive failure
        verified+=ready; ++done;
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
        [_startup lock];
        if (!_startupCancelled) {
            _startupArchiveDone=done;
            _startupArchiveFailed=done-verified;
            [_startup broadcast];
        }
        [_startup unlock];
#endif
    }
#if TARGET_OS_IOS
    g3_mobile_log("pso-archive-prep required=%lu verified=%lu failed=%lu unresolved=%lu published=%d",
                  (unsigned long)missing.count,(unsigned long)verified,(unsigned long)(done-verified),(unsigned long)(missing.count-done),published);
#else
    fprintf(stderr,"pso-archive-prep required=%lu verified=%lu failed=%lu unresolved=%lu published=%d\n",
            (unsigned long)missing.count,(unsigned long)verified,(unsigned long)(done-verified),(unsigned long)(missing.count-done),published);
#endif
}

#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
#if TARGET_OS_IOS
#define g3StartupLog g3_mobile_log
#else
#define g3StartupLog(...) ((void)0)
#endif
// Only the startup observer waits. Real demand, archive persistence and
// subsequent speculative work are independent of the UI.
- (void)observeStartupWarmup:(void (^)(NSUInteger, NSUInteger, NSUInteger))progress {
    [self observeStartupWarmup:progress archiveProgress:nil];
}
- (void)observeStartupWarmup:(void (^)(NSUInteger, NSUInteger, NSUInteger))progress
             archiveProgress:(void (^)(NSUInteger, NSUInteger, NSUInteger))archiveProgress {
    [self observeStartupWarmup:progress archiveProgress:archiveProgress deadline:clock_gettime_nsec_np(CLOCK_UPTIME_RAW)+20*NSEC_PER_SEC];
}
- (void)observeStartupWarmup:(void (^)(NSUInteger, NSUInteger, NSUInteger))progress deadline:(uint64_t)deadline {
    [self observeStartupWarmup:progress archiveProgress:nil deadline:deadline];
}
- (void)observeStartupWarmup:(void (^)(NSUInteger, NSUInteger, NSUInteger))progress
             archiveProgress:(void (^)(NSUInteger, NSUInteger, NSUInteger))archiveProgress
                    deadline:(uint64_t)deadline {
    NSAssert(!NSThread.isMainThread, @"PSO startup observation must stay off main");
    if (!_prewarmManifest || !_manifestURL || !progress) return;
    [_lock lock];
    if (!_archiveObserverDeadline || deadline<_archiveObserverDeadline) _archiveObserverDeadline=deadline;
    [_lock unlock];
    NSUInteger reported=NSUIntegerMax;
    BOOL reportedPlan=NO,showingDiscovery=NO;
    NSUInteger reportedArchive=NSUIntegerMax;
    for (;;) {
        [_startup lock];
        BOOL planned=_startupPlanned,cancelled=_startupCancelled;
        NSUInteger done=_startupDone,total=_startupTotal,failed=_startupFailed;
        NSUInteger archiveDone=_startupArchiveDone,archiveTotal=_startupArchiveTotal,archiveFailed=_startupArchiveFailed;

        const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (!cancelled && (!planned || done<total) && done==reported && now<deadline &&
            (!archiveTotal || reportedArchive==archiveDone)) {
            const double interval=(double)MIN(deadline-now,125*NSEC_PER_MSEC)/NSEC_PER_SEC;
            [_startup waitUntilDate:[NSDate dateWithTimeIntervalSinceNow:interval]];
        }
        [_startup unlock];
        if (cancelled) return;
        if (archiveTotal && reportedArchive!=archiveDone) {
            if (archiveProgress) archiveProgress(archiveDone,archiveTotal,archiveFailed);
            reportedArchive=archiveDone;
        }
        if (planned && (!reportedPlan || done!=reported)) {
            if (total) progress(done,total,failed);
            reported=done; reportedPlan=YES;
        }
        if (planned && done>=total) {
            if (total) g3StartupLog("pso-startup complete: completed=%lu total=%lu failed=%lu",
                (unsigned long)done,(unsigned long)total,(unsigned long)failed);
            return;
        }
        if (!planned && !showingDiscovery && !archiveTotal) { progress(0,0,0); showingDiscovery=YES; }
        if (clock_gettime_nsec_np(CLOCK_UPTIME_RAW)>=deadline) {
            g3StartupLog("pso-startup deadline, warm worker continues: completed=%lu total=%lu failed=%lu",
                (unsigned long)done,(unsigned long)total,(unsigned long)failed);
            [_lock lock];
            _archivePreparationAbandoned=YES; // an already in-flight Metal call is uninterruptible
            [_lock unlock];
            return; // Never hold Play on a hung archive write or Metal compiler.
        }
        if (!planned && reported==NSUIntegerMax) reported=done;
    }
}
- (void)finishStartupRecipeReady:(BOOL)ready error:(NSError *)error {
    // A failed descriptor reconstruction or a compiler returning nil without
    // NSError is still a failure. A canceled plan isn't reported complete.
    [_startup lock];
    if (!_startupCancelled) {
        if (!ready) ++_startupFailed;
        ++_startupDone;
        [_startup broadcast];
    }
    [_startup unlock];
    if (!ready) g3StartupLog("pso-startup optional compile failed code=%ld",(long)error.code);
}
#endif

- (void)loadAndPrewarm {
    NSMutableArray<NSArray *> *tasks=[NSMutableArray array];
    if (_prewarmManifest && _manifestURL) {
        int folder=[self openManifestFolder:NO];
        NSArray *user=[self readRowsAt:folder];
        if (folder>=0) close(folder);
        NSArray *seed=_seedData && _seedShaderID ?
            [self rowsFromData:_seedData header:[NSString stringWithFormat:@"# GOW3-PSO-SEED-1\t%@\n",_seedShaderID]] : @[];
        NSMutableSet<NSString *> *queued=[NSMutableSet set];
        for (NSArray *rows in @[seed,user]) for (NSArray *row in rows) @autoreleasepool {
            [_lock lock]; BOOL canceled=_cancelWarm; [_lock unlock];
            if (canceled) break;
            BOOL bundled=rows==seed, compute=row.count==3;
            if (!g3String(row[0],256,NO)) continue;
            if (bundled && ![self validBundledRecipe:row[1] compute:compute]) continue;
            BOOL valid=compute ? [self decodeCompute:row[1]]!=nil : [self validDescription:row[1]];
            NSString *key=valid ? [self cacheKey:row[0] description:row[1]] : nil;
            if (!key) continue;
            [_lock lock];
            BOOL alreadyDemanded=_records[key]!=nil;
            if (!bundled && !alreadyDemanded && _recordOrder.count<G3MaxRecords) {
                _records[key]=row;
                [_recordOrder addObject:key];
            }
            [_lock unlock];
            if (!alreadyDemanded && ![queued containsObject:key] && queued.count<G3MaxRecords) {
                [queued addObject:key];
                [tasks addObject:@[row,@(bundled)]];
            }
        }
        const char *priority=getenv("G3_PSO_PRIORITY");
        if (priority && !strcmp(priority,"1") && user.count) {
            NSUInteger moved=g3RankWarmTasks(tasks,[NSSet setWithArray:user]);
            fprintf(stderr,"Metal 4 priority warmup: %lu/%lu tasks moved\n",
                    (unsigned long)moved,(unsigned long)tasks.count);
        }
    }
    // Let successful demands persist as soon as the old rows have been merged,
    // without making them wait for all background compilations to finish.
    dispatch_group_leave(_loaded);
    // Persistence waits only for the immutable previous TSV snapshot to be
    // merged. Optional archive preparation can outlive the launch observer;
    // it cannot hold successful gameplay writes behind that snapshot latch.
    // Start the ordinary live prewarm plan only after this phase returns.
    if (_prewarmManifest && _manifestURL) [self prepareOfflineArchiveRows:[self archiveExpansion]];
#if TARGET_OS_IOS
    if (_prewarmManifest && _manifestURL) g3_mobile_log("pso-descriptor-prewarm records=%lu",(unsigned long)tasks.count);
#endif
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    [_startup lock];
    _startupPlanned=YES;
    _startupTotal=tasks.count;
    [_startup broadcast];
    [_startup unlock];
#endif
    [_archive waitUntilLoaded];
    for (NSArray *task in tasks) @autoreleasepool {
        [_lock lock]; BOOL canceled=_cancelWarm; [_lock unlock];
        if (canceled) break;
        NSArray *row=task[0];
        BOOL compute=row.count==3;
        // Only a worker that claims a slot may decode a row and potentially
        // realize a checked live Metal library. Raw records remain bounded.
        [self enqueueWarm:row[0] snapshot:nil description:row[1] compute:compute
                bundled:[task[1] boolValue] timeout:DISPATCH_TIME_FOREVER
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
                startup:YES
#endif
                ];
    }
}

NSErrorDomain const G3ComputeFunctionErrorDomain=@"G3ComputeFunction";
static BOOL validComputeKernel(MTL4ComputePipelineDescriptor *pipe,NSError **error) {
    id descriptor=pipe.computeFunctionDescriptor;
    if (![descriptor isKindOfClass:MTL4LibraryFunctionDescriptor.class]) {
        if (error) *error=[NSError errorWithDomain:G3ComputeFunctionErrorDomain
            code:G3ComputeMissingFunction userInfo:@{NSLocalizedDescriptionKey:@"Missing Metal compute function descriptor"}];
        return NO;
    }
    MTL4LibraryFunctionDescriptor *entry=descriptor;
    id<MTLFunction> fn=entry.name.length ? [entry.library newFunctionWithName:entry.name] : nil;
    if (fn && fn.functionType==MTLFunctionTypeKernel) return YES;
    if (error) *error=[NSError errorWithDomain:G3ComputeFunctionErrorDomain
        code:fn ? G3ComputeWrongFunctionStage : G3ComputeMissingFunction
        userInfo:@{NSLocalizedDescriptionKey:fn ? @"Metal function is not compute" : @"Missing Metal compute function"}];
    return NO;
}
static id compile(id<MTL4Compiler> compiler,id descriptor,BOOL compute,NSError **error) {
    G3_PHASE_SCOPE(compileTiming,GTPsoCompile);
    if (compute) {
#if G3_NX_AGGREGATES
        uint64_t t0=g3NxNow();
#endif
        id result=[compiler newComputePipelineStateWithDescriptor:descriptor compilerTaskOptions:nil error:error];
#if G3_NX_AGGREGATES
        g3NxAdd(NxComputeBuildNs,g3NxNow()-t0);
        if (result) g3NxAdd(NxComputeBuilt,1);
#endif
        if (result) G3_PHASE_COUNT(GPPsoCreated,1);
        return result;
    }
    id result=[compiler newRenderPipelineStateWithDescriptor:descriptor compilerTaskOptions:nil error:error];
    if (result) G3_PHASE_COUNT(GPPsoCreated,1);
    return result;
}

- (id<MTLRenderPipelineState>)pipelineForKey:(NSString *)key descriptor:(MTL4RenderPipelineDescriptor *)descriptor
                                      error:(NSError **)error {
    MTL4RenderPipelineDescriptor *snapshot=[descriptor copy];
    return [self pipeline:key descriptor:snapshot description:[self encode:snapshot] compute:NO worker:nil allowSpecRetry:YES error:error];
}
- (id<MTLComputePipelineState>)computeForKey:(NSString *)key descriptor:(MTL4ComputePipelineDescriptor *)descriptor
                                      error:(NSError **)error {
    MTL4ComputePipelineDescriptor *snapshot=[descriptor copy];
    return [self pipeline:key descriptor:snapshot description:[self encodeCompute:snapshot] compute:YES worker:nil allowSpecRetry:YES error:error];
}

- (void)beginUnkeyedDemand {
    [_lock lock];
    ++_runningDemand;
    [_lock unlock];
}

- (void)endUnkeyedDemand {
    [_lock lock];
    if (!--_runningDemand) [_lock broadcast];
    [_lock unlock];
}

- (id<MTLRenderPipelineState>)compileDirectRenderDescriptor:(MTL4RenderPipelineDescriptor *)descriptor
                                                      error:(NSError **)error {
    // Keep unregistered live/prebaked states off the shared/persistent cache
    // but give this exact synchronous compile the same scheduler priority.
    [self beginUnkeyedDemand];
    id<MTLRenderPipelineState> result=[_compiler newRenderPipelineStateWithDescriptor:descriptor
                                                                 compilerTaskOptions:nil error:error];
    if (result) atomic_fetch_add_explicit(&_unkeyedBuilt,1,memory_order_relaxed);
    [self endUnkeyedDemand];
    return result;
}

- (id)pipeline:(NSString *)key descriptor:(id)snapshot description:(NSArray *)description compute:(BOOL)compute
        worker:(G3PipelineEntry *)worker allowSpecRetry:(BOOL)allowSpecRetry error:(NSError **)error {
    NSString *stableKey=[key copy];
    G3PsoExactKey *exact=[[G3PsoExactKey alloc] initWithData:[self descriptorKey:stableKey description:description]];
    if (!exact) {
        if (worker) return nil;
        G3_PHASE_COUNT(GPPsoMiss,1);
        if (compute && !validComputeKernel(snapshot,error)) return nil;
        [self beginUnkeyedDemand];
        id result=compile(_compiler,snapshot,compute,error);
        if (result) atomic_fetch_add_explicit(&_unkeyedBuilt,1,memory_order_relaxed);
        [self endUnkeyedDemand];
        return result;
    }
    [_lock lock];
    G3PipelineEntry *entry=_entries[exact];
    // A distinct synchronous demand must not have to compete with a
    // speculative compile that was still queued when it arrived. Current
    // native builds cannot be preempted; only future starts wait here.
    while (worker && !_cancelWarm && worker==entry && !worker.running && _runningDemand) {
        [_lock wait];
        entry=_entries[exact];
    }
    if (worker && (_cancelWarm || worker!=entry || worker.running)) {
        if (_cancelWarm && worker==entry && !worker.running) [_entries removeObjectForKey:exact];
        [_lock unlock];
        return nil; // canceled, claimed by demand, or stale failed token
    }
    BOOL build=!entry || !entry.running;
    if (!entry) {
        entry=[G3PipelineEntry new];
        entry.condition=[NSCondition new];
        _entries[exact]=entry;
    }
    if (build) {
        entry.running=YES;
        if (!worker) ++_runningDemand;
    } else if (!worker) entry.recent=YES;
    [_lock unlock];
    if (!build) {
        [entry.condition lock];
        if (!entry.done) {
            G3_PHASE_COUNT(GPPsoWait,1);
            G3_PHASE_SCOPE(waitTiming,GTPsoWait);
            TRACE_START(joinStart);
            while (!entry.done) [entry.condition wait];
            TRACE_END(joinStart,"join",worker!=nil,entry.done);
        } else if (entry.pipeline) G3_PHASE_COUNT(GPPsoSharedHit,1);
        id result=entry.pipeline;
        BOOL retry=allowSpecRetry && !result && entry.failedSpeculation;
        if (!result && !retry && error) *error=entry.error;
        [entry.condition unlock];
        if (retry) return [self pipeline:stableKey descriptor:snapshot description:description
                                      compute:compute worker:nil allowSpecRetry:NO error:error];
        if (result && _seedCapture) {
            [_lock lock];
            [self captureRecipe:compute ? @[stableKey,description,@"C"] : @[stableKey,description]];
            [_lock unlock];
        }
        return result;
    }
    NSString *cacheKey=g3Digest(@[exact.data]); // persistent identity remains unchanged
    G3_PHASE_COUNT(GPPsoMiss,1);
    NSError *failure=nil;
    if (!snapshot && worker)
        snapshot=compute ? [self decodeCompute:description] : [self decode:description];
    // A speculatively realized descriptor must pass the usual round trip.
    // Failure drops the entry so a later exact demand can build on its own.
    BOOL usable=snapshot && (!compute || validComputeKernel(snapshot,&failure));
    const BOOL runtime=!compute && ([description[0][0] unsignedIntegerValue]==2 || [description[1][0] unsignedIntegerValue]==2);
    TRACE_START(archiveStart);
    id result=usable ? (compute ? (id)[_archive compute:snapshot] : (id)[_archive render:snapshot]) : nil;
    if (usable && _archive) TRACE_END(archiveStart,"archive",worker!=nil,result!=nil);
    if (result) G3_PHASE_COUNT(GPPsoArchiveHit,1);
    if (result && runtime) {
        @synchronized(_liveArchiveHits) { [_liveArchiveHits addObject:result]; }
    }
    if (runtime && getenv("G3_LIVE_PSO_TRACE")) {
#if TARGET_OS_IOS
        g3_mobile_log("live-pso decision=%s key=%s vs=%s ps=%s",result ? "archive-hit" : "compile",
                      cacheKey.UTF8String,[description[0][1] UTF8String],[description[1][1] UTF8String]);
#else
        fprintf(stderr,"live-pso decision=%s key=%s vs=%s ps=%s\n",result ? "archive-hit" : "compile",
                cacheKey.UTF8String,[description[0][1] UTF8String],[description[1][1] UTF8String]);
#endif
    }
    if (usable && !result) {
        G3ArchiveEpoch *epoch=runtime ? [_archive beginLiveWorkingCapture] : nil;
        if (!epoch) epoch=[_archive beginCapture];
        TRACE_START(compilerStart);
        result=compile(epoch.compiler ?: _compiler,snapshot,compute,&failure);
        TRACE_END(compilerStart,"compiler",worker!=nil,result!=nil);
        [_archive finishCapture:epoch success:result!=nil];
        // Archive capture must remain optional even if Metal refuses it.
        if (!result && epoch) {
            TRACE_START(retry);
            result=compile(_compiler,snapshot,compute,&failure);
            TRACE_END(retry,"fallback",worker!=nil,result!=nil);
        }
        if (result) atomic_fetch_add_explicit(worker ? &_warmBuilt : &_demandBuilt,1,memory_order_relaxed);
    }
    if (result && runtime) {
        @synchronized(_liveArchiveHits) { [_livePipelineKeys setObject:cacheKey forKey:result]; }
    }
    [_lock lock];
    if (result) {
        [_completed addObject:exact];
        if (_completed.count>G3PsoResidentLimit) {
            // Same overall bound as B23, but a recent use grants a second
            // chance. Never evict the just-built entry or pending waiters.
            for (;;) {
                G3PsoExactKey *old=_completed.firstObject;
                [_completed removeObjectAtIndex:0];
                G3PipelineEntry *candidate=_entries[old];
                if (candidate==entry || candidate.recent) {
                    candidate.recent=NO;
                    [_completed addObject:old];
                    continue;
                }
                [_entries removeObjectForKey:old];
                break;
            }
        }
        NSArray *row=compute ? @[stableKey,description,@"C"] : @[stableKey,description];
        if (!g3BundledPrewarm) [self remember:row key:cacheKey];
        if (_seedCapture) [self captureRecipe:row];
    } else {
        [_entries removeObjectForKey:exact];
    }
    [entry.condition lock];
    entry.pipeline=result;
    entry.error=failure;
    entry.failedSpeculation=worker!=nil && !result;
    entry.done = YES;
    [entry.condition broadcast];
    [entry.condition unlock];
    if (!worker && !--_runningDemand) [_lock broadcast];
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    BOOL startup=entry.startupTracked;
    entry.startupTracked=NO;
#endif
    [_lock unlock];
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    if (startup) [self finishStartupRecipeReady:result!=nil error:failure];
#endif
    if (!result && error) *error = failure;
    return result;
}

// Bounded prediction of an immutable, already validated descriptor only:
// the manifest loader follows its seed/user order; no live PM4 replay or
// state guessing. Demand takes an exact queued token itself, like nxnative
// 7385d9c7 pso_pend_slot/start/take, or waits only for that exact running job.
- (void)enqueueWarm:(NSString *)key snapshot:(id)snapshot description:(NSArray *)description
           compute:(BOOL)compute bundled:(BOOL)bundled timeout:(dispatch_time_t)timeout
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
         startup:(BOOL)startup
#endif
         {
    NSString *stableKey=[key copy];
    G3PsoExactKey *exact=[[G3PsoExactKey alloc] initWithData:[self descriptorKey:stableKey description:description]];
    if (!exact) {
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
        if (startup) [self finishStartupRecipeReady:NO error:nil];
#endif
        return;
    }
    if (timeout==DISPATCH_TIME_FOREVER) {
        // The loader must be able to release its raw plan if canceled while
        // the worker is in an uninterruptible Metal compiler call.
        while (dispatch_semaphore_wait(_warmSlots,dispatch_time(DISPATCH_TIME_NOW,100*NSEC_PER_MSEC))) {
            [_lock lock]; BOOL canceled=_cancelWarm; [_lock unlock];
            if (canceled) return;
        }
    } else if (dispatch_semaphore_wait(_warmSlots,timeout)) return;
    [_lock lock];
    G3PipelineEntry *entry=_entries[exact];
    if (_cancelWarm || entry) {
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
        // The exact same descriptor may already be running on a demand
        // thread. Do not count it until that owner really publishes a result.
        BOOL terminal=startup && !_cancelWarm && entry.done;
        BOOL ready=entry.pipeline!=nil;
        NSError *failure=entry.error;
        if (startup && !_cancelWarm && entry && !terminal) entry.startupTracked=YES;
#endif
        [_lock unlock];
        dispatch_semaphore_signal(_warmSlots);
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
        if (terminal) [self finishStartupRecipeReady:ready error:failure];
#endif
        return;
    }
    entry=[G3PipelineEntry new];
    entry.condition=[NSCondition new];
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    entry.startupTracked=startup;
#endif
    _entries[exact]=entry;
    [_lock unlock];
    dispatch_group_async(_warmJobs,_warmWorker,^{ @autoreleasepool {
        // Only the manifest loader submits with an infinite slot timeout.
        // Leave this token claimable by demand throughout archive rotation.
        if (timeout==DISPATCH_TIME_FOREVER) [self->_archive allowCaptureTurnover];
        g3BundledPrewarm=bundled;
        [self pipeline:stableKey descriptor:snapshot description:description compute:compute worker:entry allowSpecRetry:NO error:nil];
        g3BundledPrewarm=NO;
        dispatch_semaphore_signal(self->_warmSlots);
    } });
}

- (void)prewarmKey:(NSString *)key descriptor:(MTL4RenderPipelineDescriptor *)descriptor {
    MTL4RenderPipelineDescriptor *snapshot=[descriptor copy];
    [self enqueueWarm:key snapshot:snapshot description:[self encode:snapshot] compute:NO
              bundled:NO timeout:DISPATCH_TIME_NOW
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
              startup:NO
#endif
              ];
}

- (void)cancelSpeculation {
    // Starting a Metal compile is irreversible. Allow it to finish; no
    // queued future is allowed to begin once the Screen tears down.
    [_lock lock];
    _cancelWarm=YES;
    [_lock broadcast];
    [_lock unlock];
#if TARGET_OS_IOS || defined(G3_TEST_STARTUP_WARMUP)
    [_startup lock];
    _startupCancelled=YES;
    [_startup broadcast];
    [_startup unlock];
#endif
}

- (void)flushArchive {
#if TARGET_OS_IOS
    g3_mobile_log("pso-compile-session prep=%u warm=%u demand=%u unkeyed=%u",
                  atomic_load(&_prepBuilt),atomic_load(&_warmBuilt),
                  atomic_load(&_demandBuilt),atomic_load(&_unkeyedBuilt));
#endif
    [_archive reportAndFlush];
}
- (G3ArchiveCounts)archiveCounts { return _archive ? _archive.counts : (G3ArchiveCounts){0}; }
- (void)waitUntilIdle {
    dispatch_sync(_warmQueue, ^{});
    dispatch_group_wait(_warmJobs,DISPATCH_TIME_FOREVER);
    dispatch_sync(_ioQueue, ^{});
    [_archive waitUntilIdle];
}
@end

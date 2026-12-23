// SPDX-License-Identifier: GPL-2.0-or-later
// Metal 4 CaptureBinaries epochs/direct archive lookup adapted from seedds
// nxnative (MIT), ae275e9e, dm/gfx/nvn/nvn_mtl.m:6639-6910,7030-7032.
#import "MetalArchive.h"
#import "MobileLog.h"
#import <sys/stat.h>
#import <stdatomic.h>
#import <unistd.h>

enum { EpochEntries=24, EpochsPending=2, MaxFiles=12,
       MaxFile=24*1024*1024, MaxTotal=96*1024*1024 };
static const char *archivePattern="^[a-f0-9]{64}\\.[0-9]{16}\\.[a-f0-9-]{36}\\.mtl4a$";

@interface G3ArchiveEpoch () {
@public
    id<MTL4PipelineDataSetSerializer> serializer;
    dispatch_group_t pending;
    unsigned issued;
    atomic_uint successes;
}
@property(nonatomic,readwrite) id<MTL4Compiler> compiler;
@end
@implementation G3ArchiveEpoch
@end

@implementation G3MetalArchive {
    id<MTLDevice> _device;
    NSString *_identity;
    NSURL *_root;
    NSLock *_lock;
    NSRegularExpression *_archivePattern;
    dispatch_queue_t _io;
    dispatch_group_t _writes;
    G3ArchiveEpoch *_current;
    // Only _io mutates this map; readers obtain an immutable snapshot below.
    NSMutableDictionary<NSString *,id<MTL4Archive>> *_opened;
    NSArray<id<MTL4Archive>> *_snapshot;
    unsigned _sealed;
    BOOL _timer, _flushQueued;
    BOOL _usable;
    _Atomic(uint64_t) _renderHits,_computeHits,_compiled,_saved,_renderMisses,_computeMisses;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity {
    if (!(self=[super init])) return nil;
    _device=device;
    _root=root;
    _identity=[identity copy];
    _archivePattern=[NSRegularExpression regularExpressionWithPattern:@(archivePattern) options:0 error:nil];
    _lock=[NSLock new];
    _io=dispatch_queue_create("org.gow3.metal4.archive",dispatch_queue_attr_make_with_qos_class(
        DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
    _writes=dispatch_group_create();
    _opened=[NSMutableDictionary dictionary];
    dispatch_async(_io, ^{ @autoreleasepool { [self load]; } });
    return self;
}

- (G3ArchiveEpoch *)newEpoch {
    MTL4PipelineDataSetSerializerDescriptor *s=[MTL4PipelineDataSetSerializerDescriptor new];
    s.configuration=MTL4PipelineDataSetSerializerConfigurationCaptureBinaries;
    G3ArchiveEpoch *epoch=[G3ArchiveEpoch new];
    epoch->serializer=[_device newPipelineDataSetSerializerWithDescriptor:s];
    if (!epoch->serializer) return nil;
    MTL4CompilerDescriptor *d=[MTL4CompilerDescriptor new];
    d.pipelineDataSetSerializer=epoch->serializer;
    epoch.compiler=[_device newCompilerWithDescriptor:d error:nil];
    if (!epoch.compiler) return nil;
    epoch->pending=dispatch_group_create();
    return epoch;
}

static size_t archiveSize(NSURL *url) {
    struct stat st;
    if (lstat(url.fileSystemRepresentation,&st) || !S_ISREG(st.st_mode) ||
        st.st_size<=0 || st.st_size>MaxFile) return 0;
    return (size_t)st.st_size;
}

- (void)refreshFiles {
    NSArray<NSURL *> *files=[NSFileManager.defaultManager contentsOfDirectoryAtURL:_root
        includingPropertiesForKeys:nil options:0 error:nil];
    NSMutableArray<NSURL *> *managed=[NSMutableArray array];
    for (NSURL *file in files) {
        NSString *name=file.lastPathComponent;
        if ([_archivePattern numberOfMatchesInString:name options:0 range:NSMakeRange(0,name.length)])
            [managed addObject:file];
    }
    // Generation timestamps are fixed-width decimal, independent of an
    // identity's prefix. Prune our oldest generations across library updates.
    [managed sortUsingComparator:^NSComparisonResult(NSURL *left,NSURL *right) {
        return [[right.lastPathComponent substringFromIndex:65]
                compare:[left.lastPathComponent substringFromIndex:65] options:NSLiteralSearch];
    }];
    size_t total=0;
    unsigned kept=0;
    NSMutableSet<NSString *> *opened=[NSMutableSet set];
    NSMutableArray<id<MTL4Archive>> *snapshot=[NSMutableArray array];
    for (NSURL *file in managed) {
        size_t bytes=archiveSize(file);
        NSString *name=file.lastPathComponent;
        if (!bytes || kept>=MaxFiles || total+bytes>MaxTotal) {
            // Only remove entries in our private, versioned file namespace,
            // not symlinks, unrelated files or anything in the save directory.
            struct stat st;
            if (!lstat(file.fileSystemRepresentation,&st) && S_ISREG(st.st_mode))
                unlink(file.fileSystemRepresentation);
            continue;
        }
        ++kept;
        total+=bytes;
        if (![name hasPrefix:[_identity stringByAppendingString:@"."]]) continue;
        id<MTL4Archive> archive=_opened[name] ?: [_device newArchiveWithURL:file error:nil];
        if (archive) {
            _opened[name]=archive;
            [opened addObject:name];
            [snapshot addObject:archive];
        } else unlink(file.fileSystemRepresentation); // corrupt cache, not game data
    }
    for (NSString *name in _opened.allKeys) if (![opened containsObject:name]) [_opened removeObjectForKey:name];
    [_lock lock]; _snapshot=[snapshot copy]; [_lock unlock];
}

- (void)load {
    if (!_root.isFileURL || _identity.length!=64 ||
        ![NSFileManager.defaultManager createDirectoryAtURL:_root withIntermediateDirectories:YES attributes:nil error:nil])
        return;
    struct stat st;
    if (lstat(_root.fileSystemRepresentation,&st) || !S_ISDIR(st.st_mode)) return;
    _usable=YES;
    // Remove private temporary files stranded by process death. We never
    // reuse a partial generation; the previously published files stay intact.
    for (NSURL *file in [NSFileManager.defaultManager contentsOfDirectoryAtURL:_root
                            includingPropertiesForKeys:nil options:0 error:nil]) {
        NSString *name=file.lastPathComponent;
        if (name.length==9+36+6 && [name hasPrefix:@".capture-"] && [name hasSuffix:@".mtl4a"]) {
            NSUUID *uuid=[[NSUUID alloc] initWithUUIDString:[name substringWithRange:NSMakeRange(9,36)]];
            struct stat temporary;
            if (uuid && !lstat(file.fileSystemRepresentation,&temporary) && S_ISREG(temporary.st_mode))
                unlink(file.fileSystemRepresentation);
        }
    }
    [self refreshFiles];
    G3ArchiveEpoch *epoch=[self newEpoch];
    [_lock lock]; _current=epoch; NSUInteger files=_snapshot.count; [_lock unlock];
#if TARGET_OS_IOS
    g3_mobile_log("pso-archive-loaded files=%lu capture=%d",(unsigned long)files,epoch!=nil);
#else
    (void)files;
#endif
}

- (NSArray<id<MTL4Archive>> *)archives {
    [_lock lock]; NSArray *result=_snapshot; [_lock unlock];
    return result;
}
- (id<MTLRenderPipelineState>)render:(MTL4RenderPipelineDescriptor *)descriptor {
    for (id<MTL4Archive> archive in [self archives]) {
        id<MTLRenderPipelineState> p=[archive newRenderPipelineStateWithDescriptor:descriptor error:nil];
        if (!p || (descriptor.options.shaderReflection && !p.reflection)) continue;
        uint64_t previous=atomic_fetch_add_explicit(&_renderHits,1,memory_order_relaxed);
#if TARGET_OS_IOS
        if (!previous) g3_mobile_log("pso-archive-hit render");
#else
        (void)previous;
#endif
        return p;
    }
    atomic_fetch_add_explicit(&_renderMisses,1,memory_order_relaxed);
    return nil;
}
- (id<MTLComputePipelineState>)compute:(MTL4ComputePipelineDescriptor *)descriptor {
    for (id<MTL4Archive> archive in [self archives]) {
        id<MTLComputePipelineState> p=[archive newComputePipelineStateWithDescriptor:descriptor error:nil];
        if (!p) continue;
        uint64_t previous=atomic_fetch_add_explicit(&_computeHits,1,memory_order_relaxed);
#if TARGET_OS_IOS
        if (!previous) g3_mobile_log("pso-archive-hit compute");
#else
        (void)previous;
#endif
        return p;
    }
    atomic_fetch_add_explicit(&_computeMisses,1,memory_order_relaxed);
    return nil;
}

- (G3ArchiveEpoch *)beginCapture {
    [_lock lock];
    G3ArchiveEpoch *epoch=_current;
    BOOL full=NO;
    if (epoch && epoch->issued<EpochEntries) {
        dispatch_group_enter(epoch->pending);
        full=++epoch->issued==EpochEntries;
    } else epoch=nil;
    [_lock unlock];
    if (full) [self flush];
    return epoch;
}

- (void)finishCapture:(G3ArchiveEpoch *)epoch success:(BOOL)success {
    if (!epoch) return;
    if (success) {
        atomic_fetch_add_explicit(&epoch->successes,1,memory_order_relaxed);
        uint64_t previous=atomic_fetch_add_explicit(&_compiled,1,memory_order_relaxed);
#if TARGET_OS_IOS
        if (!previous) g3_mobile_log("pso-archive-miss compiled-and-captured");
#else
        (void)previous;
#endif
    }
    dispatch_group_leave(epoch->pending);
    [_lock lock];
    BOOL arm=!_timer;
    if (arm) _timer=YES;
    [_lock unlock];
    if (arm) {
        __weak G3MetalArchive *weak=self;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC),_io,^{ @autoreleasepool {
            G3MetalArchive *cache=weak;
            if (!cache) return;
            [cache->_lock lock]; cache->_timer=NO; [cache->_lock unlock];
            [cache seal];
        } });
    }
}

- (void)write:(G3ArchiveEpoch *)epoch {
    unsigned entries=atomic_load_explicit(&epoch->successes,memory_order_relaxed);
    if (!entries) return;
    NSURL *temporary=[_root URLByAppendingPathComponent:[NSString stringWithFormat:@".capture-%@.mtl4a",
                                                      NSUUID.UUID.UUIDString.lowercaseString]];
    uint64_t timestamp=(uint64_t)(NSDate.date.timeIntervalSince1970*1000000.0);
    NSString *name=[NSString stringWithFormat:@"%@.%016llu.%@.mtl4a",_identity,
                    (unsigned long long)timestamp,NSUUID.UUID.UUIDString.lowercaseString];
    NSURL *destination=[_root URLByAppendingPathComponent:name];
    NSError *error=nil;
    BOOL wrote=[epoch->serializer serializeAsArchiveAndFlushToURL:temporary error:&error];
    size_t bytes=wrote ? archiveSize(temporary) : 0;
    // Don't publish an empty file or one the current device cannot actually open.
    id<MTL4Archive> verified=bytes ? [_device newArchiveWithURL:temporary error:&error] : nil;
    if (verified && rename(temporary.fileSystemRepresentation,destination.fileSystemRepresentation)==0) {
        _opened[name]=verified;
        [self refreshFiles];
        if (_opened[name]) atomic_fetch_add_explicit(&_saved,1,memory_order_relaxed);
#if TARGET_OS_IOS
        G3ArchiveCounts c=self.counts;
        g3_mobile_log("pso-archive-flush entries=%u bytes=%zu kept=%d renderHits=%llu computeHits=%llu",
                      entries,bytes,_opened[name]!=nil,(unsigned long long)c.renderHits,(unsigned long long)c.computeHits);
#endif
    } else {
        unlink(temporary.fileSystemRepresentation);
#if TARGET_OS_IOS
        g3_mobile_log("pso-archive-flush-failed entries=%u code=%ld",entries,(long)error.code);
#endif
    }
}

// Detach the epoch on the IO queue. The serializer never sees another
// compiler request. A hung compile holds only its epoch, not the game or IO.
- (void)seal {
    if (!_usable) return;
    [_lock lock];
    G3ArchiveEpoch *epoch=_current;
    if (!epoch || !epoch->issued || _sealed>=EpochsPending) {
        [_lock unlock];
        return;
    }
    _current=nil;
    ++_sealed;
    dispatch_group_enter(_writes);
    [_lock unlock];
    G3ArchiveEpoch *next=[self newEpoch];
    [_lock lock]; _current=next; [_lock unlock];
    dispatch_group_notify(epoch->pending,_io,^{ @autoreleasepool {
        [self write:epoch];
        [self->_lock lock]; --self->_sealed; [self->_lock unlock];
        // If the next epoch filled while two were pending, free it now.
        [self->_lock lock];
        BOOL full=self->_current && self->_current->issued==EpochEntries;
        [self->_lock unlock];
        if (full) [self seal];
        dispatch_group_leave(self->_writes);
    } });
}

- (void)flush {
    [_lock lock];
    BOOL enqueue=!_flushQueued;
    _flushQueued=YES;
    [_lock unlock];
    if (enqueue) dispatch_async(_io,^{ @autoreleasepool {
        [self->_lock lock]; self->_flushQueued=NO; [self->_lock unlock];
        [self seal];
    } });
}
- (void)reportAndFlush {
    [self flush];
#if TARGET_OS_IOS
    dispatch_async(_io,^{ @autoreleasepool {
        G3ArchiveCounts c=self.counts;
        g3_mobile_log("pso-archive-session renderHit=%llu renderMiss=%llu computeHit=%llu computeMiss=%llu captured=%llu filesWritten=%llu",
                      (unsigned long long)c.renderHits,(unsigned long long)c.renderMisses,
                      (unsigned long long)c.computeHits,(unsigned long long)c.computeMisses,
                      (unsigned long long)c.compiled,(unsigned long long)c.saved);
    } });
#endif
}
- (void)waitUntilLoaded { dispatch_sync(_io,^{}); }
- (void)waitUntilIdle {
    [self flush];
    dispatch_sync(_io,^{});
    dispatch_group_wait(_writes,DISPATCH_TIME_FOREVER);
    dispatch_sync(_io,^{});
}
- (G3ArchiveCounts)counts {
    return (G3ArchiveCounts){atomic_load(&_renderHits),atomic_load(&_computeHits),
                             atomic_load(&_compiled),atomic_load(&_saved),
                             atomic_load(&_renderMisses),atomic_load(&_computeMisses)};
}
@end

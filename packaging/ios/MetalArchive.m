// SPDX-License-Identifier: GPL-2.0-or-later
// Metal 4 CaptureBinaries epochs/direct archive lookup adapted from seedds
// nxnative (MIT), ae275e9e, dm/gfx/nvn/nvn_mtl.m:6639-6910,7030-7032.
#import "MetalArchive.h"
#import "MobileLog.h"
#include "NxTiming.h"
#import <sys/stat.h>
#import <sys/file.h>
#import <sys/clonefile.h>
#import <fcntl.h>
#import <dirent.h>
#import <CommonCrypto/CommonDigest.h>
#import <stdatomic.h>
#import <unistd.h>

// A full 512-row warm list takes eight ordinary files. Leave room for
// short launches, the separate preparation batch and older partial files.
// Bound the linear lookup as well as the bytes retained on disk.
enum { EpochEntries=64, EpochsPending=2, MaxFiles=24,
       MaxFile=24*1024*1024, MaxTotal=96*1024*1024,
       LiveEpochEntries=64, LiveReservedFiles=2, MaxLiveFile=8*1024*1024,
       LiveIdleSeconds=20, ReceiptTransactionMax=MaxFiles+1 };
static const char *archivePattern="^[a-f0-9]{64}\\.[0-9]{16}\\.[a-f0-9-]{36}(\\.live)?\\.mtl4a$";

static int openChild(int parent, NSString *name, BOOL create) {
    if (parent<0) return -1;
    if (create && mkdirat(parent,name.fileSystemRepresentation,0700) && errno!=EEXIST) return -1;
    return openat(parent,name.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
}

int g3OpenShaderCacheFolder(NSURL *folder,BOOL archive,BOOL create) {
    NSURL *visible=archive ? folder.URLByDeletingLastPathComponent : folder;
    if (!visible.isFileURL || ![visible.lastPathComponent isEqual:@"shader-cache"] ||
        (archive && ![folder.lastPathComponent isEqual:@"pso_archive"])) return -1;
    int home=open(visible.URLByDeletingLastPathComponent.fileSystemRepresentation,
                  O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (home<0) return -1;
    int top=openChild(home,visible.lastPathComponent,create);
    close(home);
    if (top>=0 && create) {
        struct stat opened,path;
        if (!fstat(top,&opened) && !lstat(visible.fileSystemRepresentation,&path) &&
            opened.st_dev==path.st_dev && opened.st_ino==path.st_ino)
            [visible setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    }
    if (!archive) return top;
    int result=openChild(top,folder.lastPathComponent,create);
    if (top>=0) close(top);
    return result;
}

static BOOL writeBytes(int fd,const void *data,size_t length) {
    const uint8_t *bytes=data;
    while (length) {
        ssize_t n=write(fd,bytes,length);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return NO;
        bytes+=n; length-=(size_t)n;
    }
    return YES;
}

BOOL g3WriteCacheData(int folder,NSString *name,NSData *data) {
    if (folder<0) return NO;
    struct stat st;
    const char *dest=name.fileSystemRepresentation;
    if (!fstatat(folder,dest,&st,AT_SYMLINK_NOFOLLOW) && (!S_ISREG(st.st_mode) || st.st_nlink!=1))
        return NO;
    NSString *temporary=[@".index-" stringByAppendingString:NSUUID.UUID.UUIDString];
    const char *temp=temporary.fileSystemRepresentation;
    int fd=openat(folder,temp,O_WRONLY|O_NOFOLLOW|O_EXCL|O_CREAT|O_CLOEXEC,0600);
    if (fd<0) return NO;
    BOOL ok=writeBytes(fd,data.bytes,data.length);
    if (close(fd)) ok=NO;
    if (ok) ok=renameat(folder,temp,folder,dest)==0;
    if (!ok) unlinkat(folder,temp,0);
    return ok;
}

static size_t safeArchiveFDSize(int fd) {
    struct stat st;
    if (fd<0 || fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_nlink!=1 ||
        st.st_size<=0 || st.st_size>MaxFile) return 0;
    return (size_t)st.st_size;
}

static NSData *archiveDigest(int fd) {
    size_t length=safeArchiveFDSize(fd);
    if (!length || lseek(fd,0,SEEK_SET)<0) return nil;
    // Verify whole bytes of a private immutable copy before Metal opens it.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    uint8_t block[64*1024];
    size_t remaining=length;
    while (remaining) {
        ssize_t n=read(fd,block,MIN(sizeof(block),remaining));
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return nil;
        CC_SHA256_Update(&sha,block,(CC_LONG)n);
        remaining-=(size_t)n;
    }
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(digest,&sha);
#pragma clang diagnostic pop
    return [NSData dataWithBytes:digest length:sizeof(digest)];
}

static BOOL copyArchive(int source,int folder,NSString *name) {
    size_t length=safeArchiveFDSize(source);
    if (!length) return NO;
    const char *dest=name.fileSystemRepresentation;
    // APFS's copy-on-write clone keeps normal reopens from duplicating disk data.
    if (!fclonefileat(source,folder,dest,0)) return YES;
    if (lseek(source,0,SEEK_SET)<0) return NO;
    int fd=openat(folder,dest,O_WRONLY|O_NOFOLLOW|O_EXCL|O_CREAT|O_CLOEXEC,0600);
    if (fd<0) return NO;
    BOOL ok=YES;
    uint8_t buffer[64*1024];
    while (length) {
        ssize_t n=read(source,buffer,MIN(sizeof(buffer),length));
        if (n<0 && errno==EINTR) continue;
        if (n<=0 || !writeBytes(fd,buffer,(size_t)n)) { ok=NO; break; }
        length-=(size_t)n;
    }
    if (close(fd)) ok=NO;
    if (!ok) unlinkat(folder,dest,0);
    return ok;
}

@interface G3ArchiveFile : NSObject {
@public
    atomic_uint demands;
    // A missing index can be rebuilt from confirmed hits. A learned list
    // is never proof of full coverage and cannot authorize replacement.
    NSMutableSet<NSString *> *learned; // protected by _lock
}
@property(nonatomic,copy) NSArray<NSString *> *keys;
@property(nonatomic,copy) NSString *name;
@property(nonatomic) unsigned history;

@property(nonatomic,strong) id<MTL4Archive> archive;
@property(nonatomic,strong) NSURL *snapshot;
@end
@implementation G3ArchiveFile
- (void)dealloc { if (_snapshot) unlink(_snapshot.fileSystemRepresentation); }
@end

@interface G3ArchiveEpoch () {
@public
    id<MTL4PipelineDataSetSerializer> serializer;
    dispatch_group_t pending;
    unsigned issued;
    atomic_uint successes;
    BOOL liveWorking, timerArmed;
    NSMutableSet<NSString *> *keys;
    NSArray<G3ArchiveFile *> *replacing;
    NSDictionary<NSString *,id> *verify;
}
@property(nonatomic,readwrite) id<MTL4Compiler> compiler;
@end
@implementation G3ArchiveEpoch
@end

@implementation G3MetalArchive {
    id<MTLDevice> _device;
    NSString *_identity;
    NSURL *_root, *_trustedDirectory, *_receiptURL;
    NSMutableDictionary<NSString *,NSData *> *_receipts;
    int _publicFD, _trustFD, _scopeLockFD;
    BOOL _privateMacScope;
    NSCondition *_lock;
    NSRegularExpression *_archivePattern;
    dispatch_queue_t _io, _writer;
    dispatch_group_t _writes;
    G3ArchiveEpoch *_current,*_working;
    BOOL _workingStarting,_workingWriting,_workingPending,_workingTimer;
    uint64_t _workingGeneration;
    // Initial load on _io precedes all seals. Only _writer mutates the
    // map and receipts thereafter. Readers use immutable snapshots.
    NSMutableDictionary<NSString *,G3ArchiveFile *> *_opened;
    NSArray<G3ArchiveFile *> *_snapshot, *_unindexed;
    NSMutableDictionary<NSString *,G3ArchiveFile *> *_byKey;
    NSDictionary *_savedIndex;
    _Atomic(uint64_t) _probes,_compacted,_evicted,_rejected,_compactionBuilds;
    unsigned _sealed;
    BOOL _flushQueued, _sealDeferred, _rotating, _turnoverWaited;
    BOOL _usable;
    _Atomic(uint64_t) _renderHits,_computeHits,_compiled,_saved,_renderMisses,_computeMisses;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity {
    return [self initWithDevice:device root:root identity:identity trustedDirectory:nil];
}
- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity
              trustedDirectory:(NSURL *)trustedDirectory {
    return [self initWithDevice:device root:root identity:identity trustedDirectory:trustedDirectory privateMacScope:NO];
}
- (instancetype)initWithDevice:(id<MTLDevice>)device
                          root:(NSURL *)root identity:(NSString *)identity
              trustedDirectory:(NSURL *)trustedDirectory privateMacScope:(BOOL)privateMacScope {
    if (!(self=[super init])) return nil;
    _device=device;
    _root=root;
    _trustedDirectory=trustedDirectory;
    _receiptURL=[trustedDirectory URLByAppendingPathComponent:@"receipts.plist"];
    _receipts=[NSMutableDictionary dictionary];
    _privateMacScope=privateMacScope;
    _publicFD=_trustFD=_scopeLockFD=-1;
    _identity=[identity copy];
    _archivePattern=[NSRegularExpression regularExpressionWithPattern:@(archivePattern) options:0 error:nil];
    _lock=[NSCondition new];
    _io=dispatch_queue_create("org.gow3.metal4.archive",dispatch_queue_attr_make_with_qos_class(
        DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
    _writer=dispatch_queue_create("org.gow3.metal4.archive.writer",dispatch_queue_attr_make_with_qos_class(
        DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
    _writes=dispatch_group_create();
    _opened=[NSMutableDictionary dictionary];
    dispatch_async(_io, ^{ @autoreleasepool { [self load]; } });
    return self;
}

- (void)dealloc {
    if (_publicFD>=0) close(_publicFD);
    if (_trustFD>=0) close(_trustFD);
    if (_scopeLockFD>=0) close(_scopeLockFD);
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
    epoch->keys=[NSMutableSet set];
    return epoch;
}

static size_t archiveSize(NSURL *url) {
    struct stat st;
    if (lstat(url.fileSystemRepresentation,&st) || !S_ISREG(st.st_mode) ||
        st.st_size<=0 || st.st_size>MaxFile) return 0;
    return (size_t)st.st_size;
}

- (BOOL)isManagedName:(NSString *)name {
    return [_archivePattern numberOfMatchesInString:name options:0 range:NSMakeRange(0,name.length)]!=0;
}

- (NSArray<NSString *> *)fileNames {
    if (!_trustedDirectory)
        return [NSFileManager.defaultManager contentsOfDirectoryAtPath:_root.path error:nil];
    int fd=openat(_publicFD,".",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if (fd<0) return @[];
    DIR *dir=fdopendir(fd);
    if (!dir) { close(fd); return @[]; }
    NSMutableArray *names=[NSMutableArray array];
    struct dirent *entry;
    while ((entry=readdir(dir))) {
        NSString *name=@(entry->d_name);
        if ([self isManagedName:name]) [names addObject:name];
    }
    closedir(dir);
    return names;
}

- (BOOL)saveReceipts {
    NSData *data=[NSPropertyListSerialization dataWithPropertyList:_receipts format:NSPropertyListBinaryFormat_v1_0
                                                          options:0 error:nil];
    return data.length<=16384 && data.length && g3WriteCacheData(_trustFD,_receiptURL.lastPathComponent,data);
}

- (G3ArchiveFile *)verifiedPublicFile:(NSString *)name size:(size_t *)size {
    NSData *receipt=_receipts[name];
    if (!receipt) return nil; // never pass an imported file straight to Metal
    int fd=openat(_publicFD,name.fileSystemRepresentation,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    *size=safeArchiveFDSize(fd);
    NSString *stage=[NSString stringWithFormat:@".stage-%@.mtl4a",NSUUID.UUID.UUIDString];
    BOOL copied=*size && copyArchive(fd,_trustFD,stage);
    if (fd>=0) close(fd);
    if (!copied) return nil;
    G3ArchiveFile *record=[G3ArchiveFile new];
    record.snapshot=[_trustedDirectory URLByAppendingPathComponent:stage];
    fd=openat(_trustFD,stage.fileSystemRepresentation,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    NSData *digest=archiveDigest(fd);
    if (fd>=0) close(fd);
    if (![receipt isEqual:digest]) return nil; // snapshot drops on returning nil
    record.archive=[_device newArchiveWithURL:record.snapshot error:nil];
    return record.archive ? record : nil;
}

// The index only routes lookups. Metal still receives the full descriptor
// and only receipt-verified snapshots can enter the public cache lookup.
static NSString *const IndexFile=@"pipeline-index.plist";
static BOOL validIndexKey(id key) {
    return [key isKindOfClass:NSString.class] && [key length]==64 &&
        [key rangeOfCharacterFromSet:[[NSCharacterSet characterSetWithCharactersInString:
                                       @"0123456789abcdef"] invertedSet]].location==NSNotFound;
}
- (void)readIndex {
    int parent=_trustedDirectory ? _trustFD : open(_root.fileSystemRepresentation,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    int fd=openat(parent,IndexFile.fileSystemRepresentation,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if (!_trustedDirectory && parent>=0) close(parent);
    if (fd<0) return;
    size_t size=safeArchiveFDSize(fd);
    if (size && size<=512*1024) {
        NSMutableData *data=[NSMutableData dataWithLength:size];
        if (read(fd,data.mutableBytes,size)==(ssize_t)size) {
            id saved=[NSPropertyListSerialization propertyListWithData:data options:NSPropertyListImmutable format:NULL error:nil];
            if ([saved isKindOfClass:NSDictionary.class] && [saved count]<=ReceiptTransactionMax) _savedIndex=saved;
        }
    }
    close(fd);
}
- (void)restoreIndexFor:(G3ArchiveFile *)file name:(NSString *)name {
    file.name=name;
    id row=_savedIndex[name];
    if (![row isKindOfClass:NSDictionary.class]) return;
    id list=row[@"keys"];
    if (![list isKindOfClass:NSArray.class] || [list count]>EpochEntries) return;
    for (id key in list) if (!validIndexKey(key)) return;
    if ([row[@"partial"] isEqual:@YES]) file->learned=[NSMutableSet setWithArray:list];
    else file.keys=list;
    if ([row[@"heat"] isKindOfClass:NSNumber.class])
        file.history=MIN(1024u,[row[@"heat"] unsignedIntValue])/2;
}
static unsigned heat(G3ArchiveFile *file) {
    return file ? file.history+atomic_load_explicit(&file->demands,memory_order_relaxed) : 0;
}
- (BOOL)saveIndex {
    NSMutableDictionary *index=[NSMutableDictionary dictionary];
    for (G3ArchiveFile *file in _opened.allValues) {
        [_lock lock];
        NSArray *keys=file.keys ?: file->learned.allObjects;
        [_lock unlock];
        if (keys.count) index[file.name]=@{@"keys":keys,@"heat":@(heat(file)),@"partial":@(!file.keys.count)};
    }
    if ([index isEqual:_savedIndex] || (!index.count && !_savedIndex)) return YES;
    NSData *data=[NSPropertyListSerialization dataWithPropertyList:index format:NSPropertyListBinaryFormat_v1_0 options:0 error:nil];
    int parent=_trustedDirectory ? _trustFD : open(_root.fileSystemRepresentation,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    BOOL ok=data.length && data.length<=512*1024 && g3WriteCacheData(parent,IndexFile,data);
    if (!_trustedDirectory && parent>=0) close(parent);
    if (ok) _savedIndex=[index copy];
    else {
#if TARGET_OS_IOS
        g3_mobile_log("pso-archive-index-write-failed");
#else
        fprintf(stderr,"pso-archive-index-write-failed\n");
#endif
    }
    return ok;
}
- (void)refreshFiles {
    NSMutableArray<NSString *> *managed=[NSMutableArray array];
    for (NSString *name in [self fileNames]) if ([self isManagedName:name]) [managed addObject:name];
    NSString *prefix=[_identity stringByAppendingString:@"."];
    [managed sortUsingComparator:^NSComparisonResult(NSString *left,NSString *right) {
        if ([left hasPrefix:prefix]!=[right hasPrefix:prefix])
            return [left hasPrefix:prefix] ? NSOrderedAscending : NSOrderedDescending;
        return [[right substringFromIndex:65] compare:[left substringFromIndex:65] options:NSLiteralSearch];
    }];
    size_t total=0;
    unsigned kept=0;
    NSMutableSet<NSString *> *opened=[NSMutableSet set], *retainedReceipts=[NSMutableSet set];
    NSMutableArray<G3ArchiveFile *> *snapshot=[NSMutableArray array];
    // Only verified, same-identity working files can displace ordinary files;
    // a bad/unreceipted .live name never takes a slot. At most two such
    // files get priority within the same file and byte limits.
    NSMutableArray<NSString *> *first=[NSMutableArray array];
    NSMutableDictionary<NSString *,G3ArchiveFile *> *firstVerified=[NSMutableDictionary dictionary];
    if (_trustedDirectory) for (NSString *name in managed) {
        if (first.count>=LiveReservedFiles) break;
        if (![name hasPrefix:prefix] || ![name hasSuffix:@".live.mtl4a"] || !_receipts[name]) continue;
        struct stat st;
        if (fstatat(_publicFD,name.fileSystemRepresentation,&st,AT_SYMLINK_NOFOLLOW) ||
            !S_ISREG(st.st_mode) || st.st_nlink!=1 || st.st_size<=0 || st.st_size>MaxLiveFile) continue;
        size_t bytes=(size_t)st.st_size;
        G3ArchiveFile *file=_opened[name] ?: [self verifiedPublicFile:name size:&bytes];
        if (!file || bytes>MaxLiveFile) continue;
        firstVerified[name]=file;
        [first addObject:name];
    }
    // Give the newest generation a chance. Then prefer previously used
    // files over equally compatible cold files, retaining recency on ties.
    NSString *newest=managed.firstObject;
    NSMutableDictionary *scores=[NSMutableDictionary dictionary];
    for (NSString *name in managed) {
        G3ArchiveFile *file=_opened[name];
        if (!file) {
            file=[G3ArchiveFile new];
            [self restoreIndexFor:file name:name];
        }
        scores[name]=@(heat(file));
    }
    [managed sortWithOptions:NSSortStable usingComparator:^NSComparisonResult(NSString *a,NSString *b) {
        if ([a hasPrefix:prefix]!=[b hasPrefix:prefix]) return [a hasPrefix:prefix] ? NSOrderedAscending : NSOrderedDescending;
        if ([a isEqual:b]) return NSOrderedSame;
        if ([a isEqual:newest] || [b isEqual:newest]) return [a isEqual:newest] ? NSOrderedAscending : NSOrderedDescending;
        unsigned x=[scores[a] unsignedIntValue],y=[scores[b] unsignedIntValue];
        return x==y ? NSOrderedSame : x>y ? NSOrderedAscending : NSOrderedDescending;
    }];
    NSMutableArray<NSString *> *order=[first mutableCopy];
    for (NSString *name in managed) if (!firstVerified[name]) [order addObject:name];
    for (NSString *name in order) {
        NSURL *file=[_root URLByAppendingPathComponent:name];
        size_t bytes=0;
        G3ArchiveFile *verified=nil;
        BOOL rightIdentity=[name hasPrefix:prefix];
        if (_trustedDirectory) {
            // Only app-owned generations count against the managed quota.
            // Unknown, altered and symlinked files are ignored, not deleted.
            if (!_receipts[name]) continue;
            struct stat st;
            if (!fstatat(_publicFD,name.fileSystemRepresentation,&st,AT_SYMLINK_NOFOLLOW) &&
                S_ISREG(st.st_mode) && st.st_nlink==1 && st.st_size>0 && st.st_size<=MaxFile)
                bytes=(size_t)st.st_size;
            if (rightIdentity && bytes && kept<MaxFiles && total+bytes<=MaxTotal) {
                verified=firstVerified[name] ?: _opened[name] ?: [self verifiedPublicFile:name size:&bytes];
                if (!verified) continue;
            }
        } else bytes=archiveSize(file);
        if (!bytes || kept>=MaxFiles || total+bytes>MaxTotal) {
            if (bytes && rightIdentity) atomic_fetch_add(&_evicted,1);
            if (_trustedDirectory) {
                if (bytes) unlinkat(_publicFD,name.fileSystemRepresentation,0);
            } else {
                struct stat st;
                if (!lstat(file.fileSystemRepresentation,&st) && S_ISREG(st.st_mode)) unlink(file.fileSystemRepresentation);
            }
            continue;
        }
        ++kept; total+=bytes;
        if (_trustedDirectory) [retainedReceipts addObject:name];
        if (!rightIdentity) continue;
        G3ArchiveFile *record=verified ?: _opened[name];
        if (!record && !_trustedDirectory) {
            record=[G3ArchiveFile new];
            record.archive=[_device newArchiveWithURL:file error:nil];
            if (!record.archive) unlink(file.fileSystemRepresentation);
        }
        if (record.archive) {
            if (!record.name) [self restoreIndexFor:record name:name];
            _opened[name]=record;
            [opened addObject:name];
            [snapshot addObject:record];
        }
    }
    for (NSString *name in _opened.allKeys) if (![opened containsObject:name]) [_opened removeObjectForKey:name];
    if (_trustedDirectory) {
        BOOL changed=NO;
        for (NSString *name in _receipts.allKeys) if (![retainedReceipts containsObject:name]) {
            [_receipts removeObjectForKey:name]; changed=YES;
        }
        if (changed) [self saveReceipts];
    }
    NSMutableDictionary *lookup=[NSMutableDictionary dictionary];
    NSMutableArray *unknown=[NSMutableArray array];
    [_lock lock];
    for (G3ArchiveFile *file in snapshot) {
        if (!file.keys.count) [unknown addObject:file];
        for (NSString *key in file.keys ?: file->learned) if (!lookup[key]) lookup[key]=file;
    }
    _snapshot=[snapshot copy]; _unindexed=[unknown copy]; _byKey=lookup;
    [_lock unlock];
}

- (void)load {
    if (!_root.isFileURL || _identity.length!=64) return;
    struct stat st;
    if (_privateMacScope) {
        // Take a nonblocking lease before opening/publishing archives. Two
        // Mac instances must not prune each other's active files/receipts.
        // A busy or unsafe scope is a missed cache, not a launch failure.
        if (!_trustedDirectory.isFileURL || ![NSFileManager.defaultManager createDirectoryAtURL:_trustedDirectory
                withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions:@0700} error:nil]) return;
        int trust=open(_trustedDirectory.fileSystemRepresentation,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        if (trust<0) return;
        int lease=openat(trust,"lease",O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600);
        close(trust);
        if (lease<0) return;
        if (fstat(lease,&st) || !S_ISREG(st.st_mode) || st.st_nlink!=1 || flock(lease,LOCK_EX|LOCK_NB)) {
            close(lease);
            return;
        }
        _scopeLockFD=lease;
    }
    if (_trustedDirectory) {
        _publicFD=g3OpenShaderCacheFolder(_root,YES,YES);
        if (_publicFD<0 || ![NSFileManager.defaultManager createDirectoryAtURL:_trustedDirectory
            withIntermediateDirectories:YES attributes:nil error:nil]) {
#if TARGET_OS_IOS
            g3_mobile_log("pso-archive-storage-unavailable");
#endif
            return;
        }
        _trustFD=open(_trustedDirectory.fileSystemRepresentation,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        if (_trustFD<0) {
#if TARGET_OS_IOS
            g3_mobile_log("pso-archive-trust-unavailable");
#endif
            return;
        }
        // A killed process may leave an unpublished COW copy in the exposed
        // folder. Remove only our exact temporary names, never links.
        int scan=openat(_publicFD,".",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
        DIR *dir=scan>=0 ? fdopendir(scan) : NULL;
        if (dir) {
            struct dirent *entry;
            while ((entry=readdir(dir))) {
                NSString *name=@(entry->d_name);
                if ([name hasPrefix:@".archive-"] && name.length==9+36 &&
                    [[NSUUID alloc] initWithUUIDString:[name substringFromIndex:9]] &&
                    !fstatat(_publicFD,entry->d_name,&st,AT_SYMLINK_NOFOLLOW) &&
                    S_ISREG(st.st_mode) && st.st_nlink==1)
                    unlinkat(_publicFD,entry->d_name,0);
            }
            closedir(dir);
        } else if (scan>=0) close(scan);
        if (!fstatat(_trustFD,_receiptURL.lastPathComponent.fileSystemRepresentation,&st,AT_SYMLINK_NOFOLLOW) &&
            S_ISREG(st.st_mode) && st.st_size<=16384) {
            NSDictionary *saved=[NSDictionary dictionaryWithContentsOfURL:_receiptURL];
            if ([saved isKindOfClass:NSDictionary.class] && saved.count<=ReceiptTransactionMax) {
                for (NSString *name in saved) if ([self isManagedName:name] &&
                    [saved[name] isKindOfClass:NSData.class] && [saved[name] length]==CC_SHA256_DIGEST_LENGTH)
                    _receipts[name]=saved[name];
            }
        }
    } else if (![NSFileManager.defaultManager createDirectoryAtURL:_root withIntermediateDirectories:YES
                         attributes:nil error:nil] || lstat(_root.fileSystemRepresentation,&st) || !S_ISDIR(st.st_mode)) return;
    [_lock lock]; _usable=YES; [_lock unlock];
    // Remove private temporary files stranded by process death. We never
    // reuse a partial generation; the previously published files stay intact.
    for (NSURL *file in [NSFileManager.defaultManager contentsOfDirectoryAtURL:_trustedDirectory ?: _root
                            includingPropertiesForKeys:nil options:0 error:nil]) {
        NSString *name=file.lastPathComponent;
        NSUInteger prefix=[name hasPrefix:@".capture-"] ? 9 : [name hasPrefix:@".stage-"] ? 7 : 0;
        if (prefix && name.length==prefix+36+6 && [name hasSuffix:@".mtl4a"]) {
            NSUUID *uuid=[[NSUUID alloc] initWithUUIDString:[name substringWithRange:NSMakeRange(prefix,36)]];
            struct stat temporary;
            if (uuid && !lstat(file.fileSystemRepresentation,&temporary) && S_ISREG(temporary.st_mode))
                unlink(file.fileSystemRepresentation);
        }
    }
    [self readIndex];
    [self refreshFiles];
    G3ArchiveEpoch *epoch=[self newEpoch];
    [_lock lock]; _current=epoch; NSUInteger files=_snapshot.count; [_lock unlock];
#if TARGET_OS_IOS
    g3_mobile_log("pso-archive-loaded files=%lu capture=%d",(unsigned long)files,epoch!=nil);
#else
    if (_privateMacScope) fprintf(stderr,"g3-pso-archive loaded files=%lu capture=%d\n",(unsigned long)files,epoch!=nil);
#endif
}

- (BOOL)containsKey:(NSString *)key {
    [_lock lock]; BOOL known=_byKey[key]!=nil; [_lock unlock];
    return known;
}
- (void)noteDemand:(NSString *)key {
    [_lock lock]; G3ArchiveFile *file=_byKey[key]; [_lock unlock];
    if (file) atomic_fetch_add_explicit(&file->demands,4,memory_order_relaxed);
}
- (void)learnHit:(NSString *)key file:(G3ArchiveFile *)file {
    if (!key || file.keys.count) return;
    [_lock lock];
    if (!_byKey[key] && [_unindexed containsObject:file] && file->learned.count<EpochEntries) {
        if (!file->learned) file->learned=[NSMutableSet set];
        [file->learned addObject:key];
        _byKey[key]=file;
    }
    [_lock unlock];
}
- (NSArray<G3ArchiveFile *> *)archivesFor:(NSString *)key {
    [_lock lock];
    G3ArchiveFile *named=key ? _byKey[key] : nil;
    NSArray *others=key ? _unindexed : _snapshot;
    [_lock unlock];
    return named ? @[named] : others;
}
- (id<MTLRenderPipelineState>)render:(MTL4RenderPipelineDescriptor *)descriptor {
    return [self render:descriptor key:nil admit:nil];
}
- (id<MTLRenderPipelineState>)render:(MTL4RenderPipelineDescriptor *)descriptor key:(NSString *)key admit:(BOOL (^)(void))admit {
    NSArray *archives=[self archivesFor:key];
#if G3_NX_AGGREGATES
    uint64_t t0=archives.count ? g3NxNow() : 0;
#endif
    for (G3ArchiveFile *file in archives) {
        if (admit && !admit()) return nil;
        atomic_fetch_add_explicit(&_probes,1,memory_order_relaxed);
        id<MTLRenderPipelineState> p=[file.archive newRenderPipelineStateWithDescriptor:descriptor error:nil];
        if (!p || (descriptor.options.shaderReflection && !p.reflection)) {
            if (key && file.keys.count) atomic_fetch_add(&_rejected,1);
            continue;
        }
        [self learnHit:key file:file];
        uint64_t previous=atomic_fetch_add_explicit(&_renderHits,1,memory_order_relaxed);
#if G3_NX_AGGREGATES
        g3NxAdd(NxHit,1); g3NxAdd(NxHitNs,g3NxNow()-t0);
#endif
#if TARGET_OS_IOS
        if (!previous) g3_mobile_log("pso-archive-hit render");
#else
        (void)previous;
#endif
        return p;
    }
#if G3_NX_AGGREGATES
    if (t0) { g3NxAdd(NxMiss,1); g3NxAdd(NxMissNs,g3NxNow()-t0); }
#endif
    atomic_fetch_add_explicit(&_renderMisses,1,memory_order_relaxed);
    return nil;
}
- (id<MTLComputePipelineState>)compute:(MTL4ComputePipelineDescriptor *)descriptor {
    return [self compute:descriptor key:nil admit:nil];
}
- (id<MTLComputePipelineState>)compute:(MTL4ComputePipelineDescriptor *)descriptor key:(NSString *)key admit:(BOOL (^)(void))admit {
    NSArray *archives=[self archivesFor:key];
#if G3_NX_AGGREGATES
    uint64_t t0=archives.count ? g3NxNow() : 0;
#endif
    for (G3ArchiveFile *file in archives) {
        if (admit && !admit()) return nil;
        atomic_fetch_add_explicit(&_probes,1,memory_order_relaxed);
        id<MTLComputePipelineState> p=[file.archive newComputePipelineStateWithDescriptor:descriptor error:nil];
        if (!p || (descriptor.options.shaderReflection && !p.reflection)) {
            if (key && file.keys.count) atomic_fetch_add(&_rejected,1);
            continue;
        }
        [self learnHit:key file:file];
        uint64_t previous=atomic_fetch_add_explicit(&_computeHits,1,memory_order_relaxed);
#if G3_NX_AGGREGATES
        g3NxAdd(NxComputeHit,1); g3NxAdd(NxComputeLookNs,g3NxNow()-t0);
#endif
#if TARGET_OS_IOS
        if (!previous) g3_mobile_log("pso-archive-hit compute");
#else
        (void)previous;
#endif
        return p;
    }
#if G3_NX_AGGREGATES
    if (t0) g3NxAdd(NxComputeLookNs,g3NxNow()-t0);
#endif
    atomic_fetch_add_explicit(&_computeMisses,1,memory_order_relaxed);
    return nil;
}

- (void)allowCaptureTurnover {
    // The serial prewarmer can otherwise compile dozens of uncaptured
    // PSOs while the writer is still opening the next serializer. Allow
    // one bounded wait per rotation, even if the writer never returns.
    [_lock lock];
    if (!_turnoverWaited && (_rotating || (_current && _current->issued==EpochEntries))) {
        _turnoverWaited=YES;
        NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:0.5];
        while (_turnoverWaited && [_lock waitUntilDate:deadline]) {}
    }
    [_lock unlock];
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

- (G3ArchiveEpoch *)beginLiveWorkingCapture {
    [_lock lock];
    BOOL start=!_working && !_workingStarting && _usable && _trustedDirectory;
    if (start) _workingStarting=YES;
    [_lock unlock];
    if (start) {
        // A complete warm archive hit never allocates a second serializer.
        G3ArchiveEpoch *fresh=[self newEpoch];
        if (fresh) fresh->liveWorking=YES;
        [_lock lock]; _working=fresh; _workingStarting=NO; [_lock unlock];
    }
    [_lock lock];
    G3ArchiveEpoch *epoch=_working;
    BOOL full=NO;
    if (epoch && epoch->issued<LiveEpochEntries) {
        dispatch_group_enter(epoch->pending);
        full=++epoch->issued==LiveEpochEntries;
    } else epoch=nil;
    [_lock unlock];
    if (full) [self flushLiveWorking];
    return epoch;
}

- (void)armLiveWorkingIdle:(uint64_t)generation {
    __weak G3MetalArchive *weak=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,LiveIdleSeconds*NSEC_PER_SEC),_io,^{ @autoreleasepool {
        G3MetalArchive *cache=weak;
        if (!cache) return;
        [cache->_lock lock];
        uint64_t latest=cache->_workingGeneration;
        BOOL idle=latest==generation;
        if (idle) cache->_workingTimer=NO;
        [cache->_lock unlock];
        if (idle) [cache sealLiveWorking];
        else [cache armLiveWorkingIdle:latest];
    }});
}

- (void)finishCapture:(G3ArchiveEpoch *)epoch success:(BOOL)success {
    [self finishCapture:epoch success:success key:nil];
}
- (void)finishCapture:(G3ArchiveEpoch *)epoch success:(BOOL)success key:(NSString *)key {
    if (!epoch) return;
    if (success) {
        if (key) @synchronized(epoch) { [epoch->keys addObject:key]; }
        atomic_fetch_add_explicit(&epoch->successes,1,memory_order_relaxed);
        uint64_t previous=atomic_fetch_add_explicit(&_compiled,1,memory_order_relaxed);
#if TARGET_OS_IOS
        if (!previous) g3_mobile_log("pso-archive-miss compiled-and-captured");
#else
        (void)previous;
#endif
    }
    dispatch_group_leave(epoch->pending);
    if (epoch->liveWorking) {
        [_lock lock];
        uint64_t generation=++_workingGeneration;
        BOOL arm=!_workingTimer;
        if (arm) _workingTimer=YES;
        [_lock unlock];
        if (arm) [self armLiveWorkingIdle:generation];
        return;
    }
    [_lock lock];
    BOOL arm=epoch==_current && !epoch->timerArmed;
    if (arm) epoch->timerArmed=YES;
    [_lock unlock];
    if (arm) {
        __weak G3MetalArchive *weak=self;
        __weak G3ArchiveEpoch *scheduled=epoch;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,3*NSEC_PER_SEC),_io,^{ @autoreleasepool {
            G3MetalArchive *cache=weak;
            if (!cache) return;
            // A full or explicitly flushed batch must not cut its
            // successor short when this old timer eventually fires.
            G3ArchiveEpoch *target=scheduled;
            if (target && target==cache->_current) [cache seal];
        } });
    }
}

- (void)write:(G3ArchiveEpoch *)epoch {
    unsigned entries=atomic_load_explicit(&epoch->successes,memory_order_relaxed);
    if (!entries) return;
    NSURL *temporary=[(_trustedDirectory ?: _root) URLByAppendingPathComponent:[NSString stringWithFormat:@".capture-%@.mtl4a",
                                                      NSUUID.UUID.UUIDString.lowercaseString]];
    uint64_t timestamp=(uint64_t)(NSDate.date.timeIntervalSince1970*1000000.0);
    NSString *name=[NSString stringWithFormat:@"%@.%016llu.%@%@.mtl4a",_identity,
                    (unsigned long long)timestamp,NSUUID.UUID.UUIDString.lowercaseString,epoch->liveWorking ? @".live" : @""];
    NSURL *destination=[_root URLByAppendingPathComponent:name];
    NSError *error=nil;
    BOOL wrote=[epoch->serializer serializeAsArchiveAndFlushToURL:temporary error:&error];
    size_t bytes=wrote ? archiveSize(temporary) : 0;
    if (epoch->liveWorking && bytes>MaxLiveFile) bytes=0;
    // Don't publish an empty file or one the current device cannot actually open.
    id<MTL4Archive> verified=bytes ? [_device newArchiveWithURL:temporary error:&error] : nil;
    G3ArchiveFile *record=[G3ArchiveFile new];
    record.archive=verified;
    record.name=name;
    if (epoch->keys.count==entries) record.keys=epoch->keys.allObjects;
    if (verified && epoch->replacing) {
        for (id d in epoch->verify.allValues) @autoreleasepool {
            BOOL compute=[d isKindOfClass:MTL4ComputePipelineDescriptor.class];
            if (compute) {
                MTL4ComputePipelineDescriptor *c=d;
                id<MTLComputePipelineState> p=[verified newComputePipelineStateWithDescriptor:c error:&error];
                if (!p || (c.options.shaderReflection && !p.reflection)) { verified=nil; break; }
            } else {
                MTL4RenderPipelineDescriptor *r=d;
                id<MTLRenderPipelineState> p=[verified newRenderPipelineStateWithDescriptor:r error:&error];
                if (!p || (r.options.shaderReflection && !p.reflection)) { verified=nil; break; }
            }
        }
    }
    BOOL published=NO;
    if (verified && _trustedDirectory) {
        int fd=open(temporary.fileSystemRepresentation,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        NSData *digest=archiveDigest(fd);
        NSString *draft=[@".archive-" stringByAppendingString:NSUUID.UUID.UUIDString];
        if (digest && copyArchive(fd,_publicFD,draft)) {
            published=renameat(_publicFD,draft.fileSystemRepresentation,_publicFD,name.fileSystemRepresentation)==0;
            if (published) {
                _receipts[name]=digest;
                // Persist the new archive's trust receipt before refreshing
                // the bounded set can remove any previous good generation.
                if ([self saveReceipts]) record.snapshot=temporary;
                else {
                    [_receipts removeObjectForKey:name];
                    unlinkat(_publicFD,name.fileSystemRepresentation,0);
                    published=NO;
                }
            } else unlinkat(_publicFD,draft.fileSystemRepresentation,0);
        }
        if (fd>=0) close(fd);
    } else if (verified) published=rename(temporary.fileSystemRepresentation,destination.fileSystemRepresentation)==0;
    if (epoch->liveWorking && getenv("G3_LIVE_PSO_TRACE")) {
#if TARGET_OS_IOS
        g3_mobile_log("live-pso-working-set entries=%u bytes=%zu committed=%d",entries,bytes,published);
#else
        fprintf(stderr,"live-pso-working-set entries=%u bytes=%zu committed=%d\n",entries,bytes,published);
#endif
    }
    if (published) {
        _opened[name]=record;
        if (epoch->replacing) {
            for (G3ArchiveFile *old in epoch->replacing) record.history+=heat(old);
            // All entries were reimported, and the receipt is durable.
            // An interrupted replacement may leave duplicate files, never
            // remove originals on a failed verification or index write.
            if (![self saveIndex]) {
                [_opened removeObjectForKey:name];
                [_receipts removeObjectForKey:name];
                unlinkat(_publicFD,name.fileSystemRepresentation,0);
                [self saveReceipts];
                return;
            }
            for (G3ArchiveFile *old in epoch->replacing) {
                unlinkat(_publicFD,old.name.fileSystemRepresentation,0);
                [_receipts removeObjectForKey:old.name];
                [_opened removeObjectForKey:old.name];
            }
            atomic_fetch_add(&_compacted,epoch->replacing.count);
        }
        [self refreshFiles];
        [self saveIndex];
        if (_trustedDirectory) [self saveReceipts];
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

// Select one size tier per launch. Small partial captures otherwise evict
// whole working sets. Require every original recipe, a successful full
// recapture and exact reimports before retiring any source file.
- (void)compactWithRecipes:(NSDictionary<NSString *,NSArray *> *)recipes
                descriptor:(id (^)(NSArray *))decode {
    if (!_trustedDirectory || !recipes.count) return;
    [_lock lock]; NSArray *files=_snapshot; [_lock unlock];
    if (files.count<9) return;
    NSMutableArray *selected=[NSMutableArray array];
    for (NSUInteger limit=8;limit<=32;limit*=2) {
        NSUInteger total=0;
        [selected removeAllObjects];
        for (G3ArchiveFile *file in files.reverseObjectEnumerator) {
            if ([file.name hasSuffix:@".live.mtl4a"]) continue;
            if (!file.keys.count || file.keys.count>limit || total+file.keys.count>EpochEntries) continue;
            BOOL complete=YES;
            for (NSString *key in file.keys) if (!recipes[key]) { complete=NO; break; }
            if (!complete) continue;
            [selected addObject:file]; total+=file.keys.count;
        }
        if (selected.count>=4 || (files.count>=MaxFiles-4 && selected.count>=2)) break;
        [selected removeAllObjects];
    }
    if (!selected.count) return;
    G3ArchiveEpoch *epoch=[self newEpoch];
    if (!epoch) return;
    NSMutableDictionary *descriptors=[NSMutableDictionary dictionary];
    for (G3ArchiveFile *file in selected) for (NSString *key in file.keys) @autoreleasepool {
        if (descriptors[key]) continue;
        NSArray *row=recipes[key];
        id d=decode(row);
        if (!d) return;
        id pipeline=row.count==3 ?
            (id)[epoch.compiler newComputePipelineStateWithDescriptor:d compilerTaskOptions:nil error:nil] :
            (id)[epoch.compiler newRenderPipelineStateWithDescriptor:d compilerTaskOptions:nil error:nil];
        if (!pipeline) return;
        atomic_fetch_add(&_compactionBuilds,1);
        descriptors[key]=d;
        [epoch->keys addObject:key];
    }
    atomic_store(&epoch->successes,(unsigned)descriptors.count);
    epoch->verify=descriptors;
    epoch->replacing=selected;
    dispatch_async(_writer,^{ @autoreleasepool {
        for (G3ArchiveFile *file in selected) if (self->_opened[file.name]!=file) return;
        [self write:epoch];
    }});
}

// Keep slow serialization and verification off the queue rotating epochs.
// Both kinds of capture still publish through one serial writer.
- (void)writeWhenReady:(G3ArchiveEpoch *)epoch completion:(dispatch_block_t)completion {
    dispatch_group_notify(epoch->pending,_writer,^{ @autoreleasepool {
        [self write:epoch];
        dispatch_async(self->_io,completion);
    }});
}

// Detach the epoch on the IO queue. The serializer never sees another
// compiler request. A hung compile holds only its epoch, not the game or IO.
- (void)seal {
    if (!_usable) return;
    [_lock lock];
    G3ArchiveEpoch *epoch=_current;
    if (!epoch || !epoch->issued) {
        [_lock unlock];
        return;
    }
    if (_sealed>=EpochsPending) {
        // A timed/manual flush may target a partial epoch. Retry once a
        // writer frees a slot, even if this epoch never receives more PSOs.
        _sealDeferred=YES;
        [_lock unlock];
        return;
    }
    _sealDeferred=NO;
    _current=nil;
    _rotating=YES;
    ++_sealed;
    dispatch_group_enter(_writes);
    [_lock unlock];
    G3ArchiveEpoch *next=[self newEpoch];
    [_lock lock];
    _current=next;
    _rotating=_turnoverWaited=NO;
    [_lock broadcast];
    [_lock unlock];
    [self writeWhenReady:epoch completion:^{ @autoreleasepool {
        [self->_lock lock];
        --self->_sealed;
        BOOL pending=self->_sealDeferred ||
            (self->_current && self->_current->issued==EpochEntries);
        [self->_lock unlock];
        if (pending) [self seal];
        dispatch_group_leave(self->_writes);
    } }];
}

- (void)sealLiveWorking {
    [_lock lock];
    G3ArchiveEpoch *epoch=_working;
    if (!epoch || !epoch->issued) {
        _workingPending=NO;
        [_lock unlock];return;
    }
    if (_workingWriting) {
        _workingPending=YES;
        [_lock unlock];return;
    }
    _working=nil;
    _workingWriting=YES;
    _workingPending=NO;
    dispatch_group_enter(_writes);
    [_lock unlock];
    // Never reuse a serializer while any of its own requests is in flight.
    [self writeWhenReady:epoch completion:^{ @autoreleasepool {
        [self->_lock lock];
        self->_workingWriting=NO;
        BOOL pending=self->_workingPending || (self->_working && self->_working->issued>=LiveEpochEntries);
        [self->_lock unlock];
        if (pending) [self sealLiveWorking];
        dispatch_group_leave(self->_writes);
    }}];
}
- (void)flushLiveWorking {
    dispatch_async(_io,^{ @autoreleasepool { [self sealLiveWorking]; } });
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
    [self flushLiveWorking];
    dispatch_async(_io,^{ dispatch_async(self->_writer,^{ [self saveIndex]; }); });
#if TARGET_OS_IOS
    dispatch_async(_io,^{ @autoreleasepool {
        G3ArchiveCounts c=self.counts;
        g3_mobile_log("pso-archive-index probes=%llu rejected=%llu mergedFiles=%llu evicted=%llu rebuilds=%llu",
                      c.probes,c.rejected,c.compacted,c.evicted,c.compactionBuilds);
        g3_mobile_log("pso-archive-session renderHit=%llu renderMiss=%llu computeHit=%llu computeMiss=%llu captured=%llu filesWritten=%llu",
                      (unsigned long long)c.renderHits,(unsigned long long)c.renderMisses,
                      (unsigned long long)c.computeHits,(unsigned long long)c.computeMisses,
                      (unsigned long long)c.compiled,(unsigned long long)c.saved);
    } });
#else
    if (_privateMacScope) dispatch_async(_io,^{ @autoreleasepool {
        G3ArchiveCounts c=self.counts;
        fprintf(stderr,"g3-pso-archive index probes=%llu rejected=%llu mergedFiles=%llu evicted=%llu rebuilds=%llu\n",
                c.probes,c.rejected,c.compacted,c.evicted,c.compactionBuilds);
        fprintf(stderr,"g3-pso-archive session renderHit=%llu renderMiss=%llu computeHit=%llu computeMiss=%llu captured=%llu filesWritten=%llu\n",
                (unsigned long long)c.renderHits,(unsigned long long)c.renderMisses,
                (unsigned long long)c.computeHits,(unsigned long long)c.computeMisses,
                (unsigned long long)c.compiled,(unsigned long long)c.saved);
    } });
#endif
}
- (void)waitUntilLoaded { dispatch_sync(_io,^{}); }
- (BOOL)flushPreparationUntil:(dispatch_time_t)deadline {
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    dispatch_async(_io,^{
        [self seal];
        dispatch_group_notify(self->_writes,self->_io,^{
            dispatch_semaphore_signal(done);
        });
    });
    return dispatch_semaphore_wait(done,deadline)==0;
}
- (void)waitUntilIdle {
    [self flush];
    [self flushLiveWorking];
    dispatch_sync(_io,^{});
    dispatch_group_wait(_writes,DISPATCH_TIME_FOREVER);
    dispatch_sync(_writer,^{ [self saveIndex]; });
    dispatch_sync(_io,^{});
}
- (G3ArchiveCounts)counts {
    return (G3ArchiveCounts){atomic_load(&_renderHits),atomic_load(&_computeHits),
                             atomic_load(&_compiled),atomic_load(&_saved),
                             atomic_load(&_renderMisses),atomic_load(&_computeMisses),
                             atomic_load(&_probes),atomic_load(&_compacted),atomic_load(&_evicted),atomic_load(&_rejected),atomic_load(&_compactionBuilds)};
}
@end

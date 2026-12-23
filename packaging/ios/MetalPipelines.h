// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "MetalArchive.h"

NS_ASSUME_NONNULL_BEGIN

// Errors raised before passing an unresolved/wrong-stage function to Metal.
extern NSErrorDomain const G3ComputeFunctionErrorDomain;
enum { G3ComputeMissingFunction=1, G3ComputeWrongFunctionStage=2 };

// An exact Metal 4 pipeline cache. On iOS, successful supported render and
// compute descriptors are remembered; Metal 4 can also reload captured
// pipelines from a device-local archive. An archive miss never skips work.
@interface G3MetalPipelines : NSObject

// Supply the actual metallib bytes so changing shader code invalidates the
// device-specific manifest. A nil supplementary library has nil bytes.
// The ordinary initializer stores its bounded manifest in the app's Caches.
- (instancetype)initWithDevice:(id<MTLDevice>)device
                     compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest
                   supplement:(nullable id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData
               supplementData:(nullable NSData *)supplementData;

// For tests or a custom local cache location; nil disables disk persistence.
- (instancetype)initWithDevice:(id<MTLDevice>)device
                     compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest
                   supplement:(nullable id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData
               supplementData:(nullable NSData *)supplementData
                  manifestURL:(nullable NSURL *)manifestURL;

- (instancetype)initWithDevice:(id<MTLDevice>)device
                     compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest
                   supplement:(nullable id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData
               supplementData:(nullable NSData *)supplementData
                  manifestURL:(nullable NSURL *)manifestURL
             archiveDirectory:(nullable NSURL *)archiveDirectory;

// Supplying a private trust directory enables the Files-visible cache:
// opaque archive bytes must match an app-written receipt before Metal opens
// an isolated snapshot. The archive and manifest go under shader-cache/.
- (instancetype)initWithDevice:(id<MTLDevice>)device
                     compiler:(id<MTL4Compiler>)compiler
                        guest:(id<MTLLibrary>)guest
                   supplement:(nullable id<MTLLibrary>)supplement
                    guestData:(NSData *)guestData
               supplementData:(nullable NSData *)supplementData
                  manifestURL:(nullable NSURL *)manifestURL
             archiveDirectory:(nullable NSURL *)archiveDirectory
             trustedDirectory:(nullable NSURL *)trustedDirectory NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// key is a stable caller hint; the actual descriptor, library identity and
// device are also checked. Unrecognized descriptors are compiled directly.
- (nullable id<MTLRenderPipelineState>)pipelineForKey:(NSString *)key
                                           descriptor:(MTL4RenderPipelineDescriptor *)descriptor
                                                error:(NSError * _Nullable * _Nullable)error;

- (nullable id<MTLComputePipelineState>)computeForKey:(NSString *)key
                                           descriptor:(MTL4ComputePipelineDescriptor *)descriptor
                                                error:(NSError * _Nullable * _Nullable)error;
- (void)flushArchive;
- (G3ArchiveCounts)archiveCounts;

// Optional look-ahead when the caller already knows an upcoming descriptor.
// The descriptor is copied; unsupported descriptors and work beyond the
// bounded queue are left to demand.
- (void)prewarmKey:(NSString *)key descriptor:(MTL4RenderPipelineDescriptor *)descriptor;

// Wait for queued prewarm and manifest writes. Intended for tests/shutdown,
// never call this on a pipeline callback or the cache's own queues.
- (void)waitUntilIdle;
@end

NS_ASSUME_NONNULL_END

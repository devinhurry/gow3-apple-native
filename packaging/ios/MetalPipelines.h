// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

NS_ASSUME_NONNULL_BEGIN

// An exact Metal 4 render-pipeline cache. Successful, supported descriptors are
// recorded locally and rebuilt on a background queue at the next launch. The
// manifest contains descriptions only; no compiled binary archive is made.
// A demand never skips a draw: it waits for the same in-flight compilation or
// compiles the requested descriptor with MTL4Compiler itself.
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
                  manifestURL:(nullable NSURL *)manifestURL NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// key is a stable caller hint; the actual descriptor, library identity and
// device are also checked. Unrecognized descriptors are compiled directly.
- (nullable id<MTLRenderPipelineState>)pipelineForKey:(NSString *)key
                                           descriptor:(MTL4RenderPipelineDescriptor *)descriptor
                                                error:(NSError * _Nullable * _Nullable)error;

// Optional look-ahead when the caller already knows an upcoming descriptor.
// The descriptor is copied; unsupported descriptors and work beyond the
// bounded queue are left to demand.
- (void)prewarmKey:(NSString *)key descriptor:(MTL4RenderPipelineDescriptor *)descriptor;

// Wait for queued prewarm and manifest writes. Intended for tests/shutdown,
// never call this on a pipeline callback or the cache's own queues.
- (void)waitUntilIdle;
@end

NS_ASSUME_NONNULL_END

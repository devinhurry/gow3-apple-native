// SPDX-License-Identifier: GPL-2.0-or-later
#import "Screen.h"
#include "Texture.h"
#import <QuartzCore/CAMetalLayer.h>

static id<MTLLibrary> library(id<MTLDevice> device, NSData *data, NSError **error) {
    if (!data.length) return nil;
    dispatch_data_t bytes = dispatch_data_create(data.bytes, data.length, nil, ^{ (void)data; });
    return [device newLibraryWithData:bytes error:error];
}

static MTL4LibraryFunctionDescriptor *function(id<MTLLibrary> code, NSString *name) {
    MTL4LibraryFunctionDescriptor *descriptor = [MTL4LibraryFunctionDescriptor new];
    descriptor.library = code;
    descriptor.name = name;
    return descriptor;
}

static void requestDraw(MTKView *view) {
#if TARGET_OS_OSX
    view.needsDisplay = YES;
#else
    [view setNeedsDisplay];
#endif
}

#ifdef GOW3_IOS_PLAY
@interface G3Screen ()
@property(atomic, strong) id<MTLTexture> gameFrame;
@end
#endif

@implementation G3Screen {
    id<MTL4CommandQueue> _queue;
    id<MTLTexture> _texture;
    id<MTLRenderPipelineState> _pipeline;
    id<MTLLibrary> _guest;
    id<MTL4Compiler> _compiler;
    NSMutableDictionary<NSString *,id<MTLRenderPipelineState>> *_pipelines;
    NSMutableDictionary<NSNumber *,id<MTLTexture>> *_surfaces;
    id<MTLTexture> _video;
    id<MTLTexture> _images[2];
    id<MTLSamplerState> _sampler, _pointSampler;
    id<MTLComputePipelineState> _resolve;
    id<MTLDepthStencilState> _writeDepth, _writeDepthOnly;
    id<MTLTexture> _depthPlane, _maskPlane;
    NSMutableDictionary<NSNumber *, NSNumber *> *_stencilAddresses;
    NSData *_imageBytes[2];
    uint32_t _imagePitch[2];
#if TARGET_OS_OSX
    BOOL _verifiedClear[16], _verifiedImage;
#endif
    id<MTLTexture> _targets[16];
    _Atomic(unsigned) _texturedSlots;
}

- (BOOL)resizeOutput:(uint32_t)width height:(uint32_t)height {
    if (!width && !height) {
        _video = nil;
        for (unsigned i=0; i<16; i++) _targets[i] = nil;
        return YES;
    }
    if (!_queue || !_pipeline) return NO;
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                  width:width height:height mipmapped:NO];
    desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    desc.storageMode = MTLStorageModePrivate;
    _video = [_device newTextureWithDescriptor:desc];
    _video.label = @"GOW3 VideoOut";
    return _video != nil;
}

static int resizeOutput(void *context, uint32_t width, uint32_t height) {
    return [(__bridge G3Screen *)context resizeOutput:width height:height];
}

static int registerTargets(void *context, unsigned first, unsigned count, const G3BufferAttribute *a) {
    G3Screen *screen = (__bridge G3Screen *)context;
    MTLPixelFormat format;
    switch (a->format) {
        case 0x80000000: format = MTLPixelFormatBGRA8Unorm_sRGB; break;
        case 0x80002200: format = MTLPixelFormatRGBA8Unorm_sRGB; break;
        case 0x88060000: format = MTLPixelFormatRGB10A2Unorm; break;
        case 0xc1060000: format = MTLPixelFormatRGBA16Float; break;
        default: return 0;
    }
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                  width:a->width height:a->height mipmapped:NO];
    desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    desc.storageMode = MTLStorageModePrivate;
#if TARGET_OS_OSX
    // The host test reads the actual guest target after GPU completion.
    desc.storageMode = MTLStorageModeShared;
#endif
    desc.usage |= MTLTextureUsagePixelFormatView;
    id<MTLTexture> pending[16] = {};
    for (unsigned i=0; i<count; i++) {
        pending[i] = [screen.device newTextureWithDescriptor:desc];
        if (!pending[i]) return 0;
        pending[i].label = [NSString stringWithFormat:@"GOW3 frame buffer %u",first+i];
    }
    for (unsigned i=0; i<count; i++) screen->_targets[first+i] = pending[i];
    return 1;
}

// The bootstrap rectangle is generated entirely from vertex_id. Its fragment
// constant has an SSBO size binding and a uniform alias after SPIRV-Cross.
// Reject pipelines that need additional inputs before assigning GPU addresses.
static BOOL matches(NSArray<id<MTLBinding>> *bindings, BOOL fragment, unsigned textures, BOOL vertexConstants) {
    unsigned mask = 0, texture = 0, sampler = 0;
    for (id<MTLBinding> binding in bindings) {
        if (!binding.isUsed) continue;
        if (fragment && binding.index < textures) {
            if (binding.type == MTLBindingTypeTexture && binding.access == MTLBindingAccessReadOnly) { texture |= 1u << binding.index; continue; }
            if (binding.type == MTLBindingTypeSampler) { sampler |= 1u << binding.index; continue; }
        }
        if (binding.type != MTLBindingTypeBuffer || binding.index > 25 ||
            binding.access != MTLBindingAccessReadOnly) return NO;
        NSUInteger capacity = binding.index == 0 ? 768 : binding.index == 2 ? 512 : 256;
        if (((id<MTLBufferBinding>)binding).bufferDataSize > capacity) return NO;
        mask |= 1u << binding.index;
    }
    if (vertexConstants) return (mask & ~10u) == ((1u << 25) | 5u);
    if (!fragment) return textures ? (mask == 0 || mask == 8) : (mask == 1);
    return (mask & ~(1u << 1)) == ((1u << 25) | 5u) && texture == ((1u << textures)-1) && (sampler == texture || !sampler);
}

- (id<MTLRenderPipelineState>)pipeline:(const G3Draw *)draw format:(MTLPixelFormat)format
    error:(NSError **)error {
    NSString *vs = [NSString stringWithFormat:@"g3_%016llx_0",draw->vs];
    NSString *ps = [NSString stringWithFormat:@"g3_%016llx_0",draw->ps];
    unsigned textured = draw->post_inputs ?: (draw->input_stencil ? 2 : (draw->input_z || draw->texture || draw->second));
    NSString *key = [NSString stringWithFormat:@"%@/%@/%lu/%u/%u/%d/%u",vs,ps,(unsigned long)format,textured,
                     draw->color_samples,draw->second!=0,draw->post_blend];
    if (_pipelines[key]) return _pipelines[key];
    MTL4RenderPipelineDescriptor *desc = [MTL4RenderPipelineDescriptor new];
    desc.vertexFunctionDescriptor = function(_guest,vs);
    desc.fragmentFunctionDescriptor = function(_guest,ps);
    desc.colorAttachments[0].pixelFormat = format;
    desc.rasterSampleCount = draw->color_samples;
    desc.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
    if (textured) {
        MTLVertexDescriptor *vertices = [MTLVertexDescriptor new];
        vertices.attributes[0].format = MTLVertexFormatFloat2;
        vertices.attributes[0].bufferIndex = 3;
        vertices.layouts[3].stride = 2*sizeof(float);
        if (draw->second) {
            desc.colorAttachments[1].pixelFormat = format;
            vertices.attributes[0].format = MTLVertexFormatFloat3;
            vertices.attributes[1].format = MTLVertexFormatFloat2;
            vertices.attributes[1].offset = 3*sizeof(float);
            vertices.attributes[1].bufferIndex = 3;
            vertices.layouts[3].stride = 5*sizeof(float);
        }
        desc.vertexDescriptor = vertices;
    }
    if (draw->texture || draw->post_blend) {
        desc.colorAttachments[0].blendingState = MTL4BlendStateEnabled;
        desc.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        desc.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        desc.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
        desc.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        if (draw->post_blend) {
            desc.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
            desc.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorZero;
            desc.colorAttachments[0].alphaBlendOperation = MTLBlendOperationMin;
        }
    }
    MTL4PipelineOptions *options = [MTL4PipelineOptions new];
    options.shaderReflection = MTL4ShaderReflectionBindingInfo;
    desc.options = options;
    id<MTLRenderPipelineState> pipeline = [_compiler newRenderPipelineStateWithDescriptor:desc
                                                                    compilerTaskOptions:nil error:error];
    if (!pipeline) return nil;
    if (!matches(pipeline.reflection.vertexBindings,NO,textured,draw->second!=0) || !matches(pipeline.reflection.fragmentBindings,YES,textured,NO)) {
        NSLog(@"Incompatible Metal 4 bindings for %@",key);
        return nil;
    }
    _pipelines[key] = pipeline;
    return pipeline;
}

- (BOOL)submit:(id<MTL4CommandBuffer>)commands retaining:(NSArray *)inFlight error:(NSError **)error {
    dispatch_semaphore_t ready = dispatch_semaphore_create(0);
    __block NSError *failed = nil;
    MTL4CommitOptions *options = [MTL4CommitOptions new];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        (void)inFlight;
        failed = feedback.error;
        dispatch_semaphore_signal(ready);
    }];
    const id<MTL4CommandBuffer> batch[] = {commands};
    [_queue commit:batch count:1 options:options];
    if (dispatch_semaphore_wait(ready,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC))) return NO;
    if (failed) { *error = failed; return NO; }
    return YES;
}

- (G3FlipResult)scanout:(int)index error:(NSError **)error {
    id<MTLTexture> target = index >= 0 ? _targets[index] : nil;
    id<MTLTexture> output = _video;
    if (!output || (index >= 0 && (!target || output.width != target.width || output.height != target.height ||
                                  target.pixelFormat != MTLPixelFormatBGRA8Unorm_sRGB))) return G3_FLIP_FAILED;
    // The output is a byte-preserving view for the unorm UI surface.
    id<MTLTexture> source = [target newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm];
    if (index >= 0 && !source) return G3_FLIP_FAILED;
    id<MTLResidencySet> set = [_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
    id<MTL4CommandAllocator> allocator = [_device newCommandAllocator];
    id<MTL4CommandBuffer> commands = [_device newCommandBuffer];
    if (!set || !allocator || !commands) return G3_FLIP_FAILED;
    [set addAllocation:output];
    if (target) [set addAllocation:target];
    [set commit];
    [commands beginCommandBufferWithAllocator:allocator];
    [commands useResidencySet:set];
    if (source) {
        id<MTL4ComputeCommandEncoder> copy = [commands computeCommandEncoder];
        if (!copy) { [commands endCommandBuffer]; return G3_FLIP_FAILED; }
        [copy copyFromTexture:source toTexture:output];
        [copy endEncoding];
    } else {
        MTL4RenderPassDescriptor *pass = [MTL4RenderPassDescriptor new];
        pass.colorAttachments[0].texture = output;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTL4RenderCommandEncoder> clear = [commands renderCommandEncoderWithDescriptor:pass];
        if (!clear) { [commands endCommandBuffer]; return G3_FLIP_FAILED; }
        [clear endEncoding];
    }
    [commands endCommandBuffer];
    if (![self submit:commands retaining:@[allocator,commands,set,output,source ?: output] error:error]) return G3_FLIP_FAILED;
    void (^callback)(BOOL) = self.frameAvailable;
    BOOL textured = index>=0 && (_texturedSlots & (1u<<index));
    if (callback) dispatch_async(dispatch_get_main_queue(),^{ callback(textured); });
    return textured ? G3_FLIP_TEXTURE : G3_FLIP_CLEAR;
}

static G3FlipResult flip(void *context, int index) {
    @autoreleasepool {
        NSError *error = nil;
        G3FlipResult result = [(__bridge G3Screen *)context scanout:index error:&error];
        if (result == G3_FLIP_FAILED) NSLog(@"Metal 4 scanout failed: %@",error);
        return result;
    }
}

- (BOOL)prepareImage:(const G3Draw *)draw {
    if (!_sampler) {
        MTLSamplerDescriptor *sampler = [MTLSamplerDescriptor new];
        sampler.minFilter = sampler.magFilter = MTLSamplerMinMagFilterLinear;
        sampler.sAddressMode = sampler.tAddressMode = MTLSamplerAddressModeClampToEdge;
        sampler.supportArgumentBuffers = YES;
        _sampler = [_device newSamplerStateWithDescriptor:sampler];
        if (!_sampler) return NO;
    }
    NSUInteger w = draw->tex_width, h = draw->tex_height;
    BOOL color = draw->tex_format == 35;
    unsigned slot = color ? 1 : 0;
    MTLPixelFormat format = color ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatR8Unorm;
    size_t length = g3_bc_size(draw->tex_pitch,h);
    if (_images[slot].width == w && _images[slot].height == h && _imagePitch[slot] == draw->tex_pitch &&
        _imageBytes[slot].length == length && !memcmp(_imageBytes[slot].bytes,draw->texture,length)) return YES;
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                  width:w height:h mipmapped:NO];
    desc.storageMode = MTLStorageModeShared;
    desc.usage = MTLTextureUsageShaderRead;
    if (!color) desc.swizzle = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed,MTLTextureSwizzleRed,
                                                   MTLTextureSwizzleRed,MTLTextureSwizzleOne);
    id<MTLTexture> texture = [_device newTextureWithDescriptor:desc];
    if (!texture) return NO;
    NSUInteger stride = color ? 4*w : w;
    NSMutableData *decoded = [NSMutableData dataWithLength:stride*h];
    if (color) g3_bc1_decode(decoded.mutableBytes,draw->texture,w,h,draw->tex_pitch);
    else g3_bc4_decode(decoded.mutableBytes,draw->texture,w,h,draw->tex_pitch);
    [texture replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:decoded.bytes bytesPerRow:stride];
    _images[slot] = texture;
    _imageBytes[slot] = [NSData dataWithBytes:draw->texture length:length];
    _imagePitch[slot] = draw->tex_pitch;
    return YES;
}

- (id<MTLTexture>)surface:(const G3Draw *)draw {
    MTLPixelFormat format = draw->depth_samples ? MTLPixelFormatDepth32Float_Stencil8 :
        draw->format == 0x60710 ? MTLPixelFormatR32Float :
        draw->format == 0x28e28 ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
    NSUInteger samples = draw->depth_samples ?: draw->color_samples;
    id<MTLTexture> target = _surfaces[@(draw->address)];
    if (target.width == draw->width && target.height == draw->height &&
        target.pixelFormat == format && target.sampleCount == samples) {
        if (draw->depth_samples) _stencilAddresses[@(draw->address)] = @(draw->stencil_address);
        return target;
    }
    if (![_device supportsTextureSampleCount:samples] || (!target && _surfaces.count >= 32)) return nil;
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                            width:draw->width height:draw->height mipmapped:NO];
    desc.storageMode = MTLStorageModePrivate;
    desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    if (draw->depth_samples || format == MTLPixelFormatBGRA8Unorm_sRGB) desc.usage |= MTLTextureUsagePixelFormatView;
    if (samples>1) {
        desc.textureType = MTLTextureType2DMultisample;
        desc.sampleCount = samples;
    }
    target = [_device newTextureWithDescriptor:desc];
    if (target) {
        _surfaces[@(draw->address)] = target;
        _stencilAddresses[@(draw->address)] = draw->depth_samples ? @(draw->stencil_address) : nil;
    }
    return target;
}

- (BOOL)clearDepth:(const G3Draw *)draw target:(id<MTLTexture>)target error:(NSError **)error {
    id<MTLResidencySet> set = [_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
    id<MTL4CommandAllocator> allocator = [_device newCommandAllocator];
    id<MTL4CommandBuffer> commands = [_device newCommandBuffer];
    if (!set || !allocator || !commands) return NO;
    [set addAllocation:target];
    [set commit];
    [commands beginCommandBufferWithAllocator:allocator];
    [commands useResidencySet:set];
    MTL4RenderPassDescriptor *pass = [MTL4RenderPassDescriptor new];
    pass.depthAttachment.texture = target;
    pass.depthAttachment.clearDepth = draw->depth;
    pass.depthAttachment.loadAction = MTLLoadActionClear;
    pass.depthAttachment.storeAction = MTLStoreActionStore;
    pass.stencilAttachment.texture = target;
    pass.stencilAttachment.clearStencil = draw->stencil;
    pass.stencilAttachment.loadAction = MTLLoadActionClear;
    pass.stencilAttachment.storeAction = MTLStoreActionStore;
    id<MTL4RenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
    if (!encoder) { [commands endCommandBuffer]; return NO; }
    [encoder endEncoding];
    [commands endCommandBuffer];
    if (![self submit:commands retaining:@[commands,allocator,set,target] error:error]) return NO;
    printf("Metal 4 depth/stencil clear %ux%u samples=%u depth=%g stencil=%u\n",
           draw->width,draw->height,draw->depth_samples,draw->depth,draw->stencil);
    return YES;
}

- (id<MTLTexture>)plane:(MTLPixelFormat)format source:(id<MTLTexture>)source {
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                          width:source.width height:source.height mipmapped:NO];
    desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
#if TARGET_OS_OSX
    desc.storageMode = MTLStorageModeShared;
#else
    desc.storageMode = MTLStorageModePrivate;
#endif
    return [_device newTextureWithDescriptor:desc];
}

- (BOOL)resolveDepth:(const G3Draw *)draw error:(NSError **)error {
    id<MTLTexture> source = _surfaces[@(draw->input_z)];
    if (!source || source.sampleCount != 2 || source.width != draw->tex_width ||
        source.height != draw->tex_height || source.pixelFormat != MTLPixelFormatDepth32Float_Stencil8 ||
        (draw->input_stencil && ![_stencilAddresses[@(draw->input_z)] isEqual:@(draw->input_stencil)])) return NO;
    id<MTLTexture> stencil = [source newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8];
    if (!stencil) return NO;
    if (!_maskPlane || _depthPlane.width != source.width || _depthPlane.height != source.height) {
        _depthPlane = [self plane:MTLPixelFormatR32Float source:source];
        _maskPlane = [self plane:MTLPixelFormatR8Unorm source:source];
    }
    if (!_pointSampler) {
        MTLSamplerDescriptor *point = [MTLSamplerDescriptor new];
        point.minFilter = point.magFilter = MTLSamplerMinMagFilterNearest;
        point.supportArgumentBuffers = YES;
        _pointSampler = [_device newSamplerStateWithDescriptor:point];
    }
    if (!_writeDepth) {
        MTLDepthStencilDescriptor *depth = [MTLDepthStencilDescriptor new];
        depth.depthCompareFunction = MTLCompareFunctionAlways;
        depth.depthWriteEnabled = YES;
        _writeDepthOnly = [_device newDepthStencilStateWithDescriptor:depth];
        MTLStencilDescriptor *replace = [MTLStencilDescriptor new];
        replace.depthStencilPassOperation = MTLStencilOperationReplace;
        depth.frontFaceStencil = depth.backFaceStencil = replace;
        _writeDepth = [_device newDepthStencilStateWithDescriptor:depth];
    }
    if (!_pointSampler || !_writeDepthOnly || !_writeDepth || !_maskPlane || !_depthPlane) return NO;
    MTL4ArgumentTableDescriptor *layout = [MTL4ArgumentTableDescriptor new];
    layout.maxTextureBindCount = 4;
    id<MTL4ArgumentTable> table = [_device newArgumentTableWithDescriptor:layout error:error];
    id<MTLResidencySet> set = [_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
    id<MTL4CommandAllocator> allocator = [_device newCommandAllocator];
    id<MTL4CommandBuffer> commands = [_device newCommandBuffer];
    if (!table || !set || !allocator || !commands) return NO;
    [table setTexture:source.gpuResourceID atIndex:0];
    [table setTexture:stencil.gpuResourceID atIndex:1];
    [table setTexture:_depthPlane.gpuResourceID atIndex:2];
    [table setTexture:_maskPlane.gpuResourceID atIndex:3];
    [set addAllocation:source];
    [set addAllocation:_depthPlane];
    [set addAllocation:_maskPlane];
    [set commit];
    [commands beginCommandBufferWithAllocator:allocator];
    [commands useResidencySet:set];
    id<MTL4ComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    if (!encoder) { [commands endCommandBuffer]; return NO; }
    [encoder setComputePipelineState:_resolve];
    [encoder setArgumentTable:table];
    [encoder dispatchThreads:MTLSizeMake(source.width,source.height,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    [encoder endEncoding];
    [commands endCommandBuffer];
    NSArray *inFlight = @[source,stencil,_depthPlane,_maskPlane,table,set,allocator,commands,_resolve];
    if (![self submit:commands retaining:inFlight error:error]) return NO;
#if TARGET_OS_OSX
    // These first two passes both sample the preceding Z=1, S=255 clear.
    if (self.depthChecks<2) {
        float z=0;
        uint8_t stencilValue=0;
        MTLRegion pixel=MTLRegionMake2D(source.width/2,source.height/2,1,1);
        [_depthPlane getBytes:&z bytesPerRow:4 fromRegion:pixel mipmapLevel:0];
        [_maskPlane getBytes:&stencilValue bytesPerRow:1 fromRegion:pixel mipmapLevel:0];
        printf("Metal 4 MSAA readback depth=%g stencil=%u\n",z,stencilValue);
        if (z!=1 || stencilValue!=255) return NO;
        self.depthChecks++;
    }
#endif
    return YES;
}

- (BOOL)drawGuest:(const G3Draw *)draw slot:(unsigned)slot error:(NSError **)error {
    // Preserve the mask when its guest memory is reused as the next color
    // target. It must remain readable until the new render pass completes.
    id<MTLTexture> mask = nil;
    if (draw->post_inputs == 2) {
        mask = _surfaces[@(draw->address)];
        if (!mask || mask.pixelFormat != MTLPixelFormatBGRA8Unorm ||
            mask.width != draw->width || mask.height != draw->height || mask.sampleCount != 1) return NO;
        [_surfaces removeObjectForKey:@(draw->address)];
    }
    if (draw->post_blend && !_surfaces[@(draw->address)]) return NO;
    id<MTLTexture> target = slot<16 ? _targets[slot] : [self surface:draw];
    if (!target || (!draw->depth_samples && target.sampleCount != draw->color_samples)) return NO;
    if (draw->depth_samples) return slot==16 && [self clearDepth:draw target:target error:error];
    if (target.pixelFormat != MTLPixelFormatBGRA8Unorm_sRGB && target.pixelFormat != MTLPixelFormatBGRA8Unorm &&
        !(draw->input_z && target.pixelFormat==MTLPixelFormatR32Float)) return NO;
    id<MTLRenderPipelineState> pipeline = [self pipeline:draw format:target.pixelFormat error:error];
    if (!pipeline) return NO;
    // Leave the translated 16384x16384 viewport in normalized coordinates.
    // The Metal viewport below maps the full viewport into this VideoOut slot.
    struct {
        float viewport[4];
        uint32_t aux[188];
        uint32_t color[128], sizes[64];
        float vertices[15];
    } data = {.viewport={8192,8192,8192,8192}};
    memcpy(data.color,draw->color,sizeof(draw->color));
    data.sizes[1] = sizeof(draw->color);
    if (draw->input_z) {
        memcpy(data.color,draw->depth_params,sizeof(draw->depth_params));
        data.sizes[1] = draw->input_stencil ? sizeof(draw->depth_params) : 16;
        data.aux[27] = data.aux[28] = draw->tex_width | (draw->tex_height<<16);
    }
    if (draw->second) {
        memcpy(data.color,draw->fragment_params,sizeof(draw->fragment_params));
        data.sizes[1] = sizeof(draw->fragment_params);
    }
    if (draw->post_inputs) {
        memcpy(data.color,draw->fragment_params,sizeof(draw->fragment_params));
        data.sizes[1] = draw->post_inputs * 16;
        data.aux[27] = data.aux[28] = draw->width | (draw->height<<16);
    }
    memcpy(data.vertices,draw->vertices,sizeof(draw->vertices));
    id<MTLBuffer> constants = [_device newBufferWithBytes:&data length:sizeof(data) options:MTLResourceStorageModeShared];
    MTL4ArgumentTableDescriptor *layout = [MTL4ArgumentTableDescriptor new];
    id<MTLTexture> image = nil, z = nil, second = nil;
    id<MTLBuffer> vertexData = nil;
    id<MTL4ArgumentTable> vertexTable = nil;
    id<MTLSamplerState> sampler = nil;
    layout.maxBufferBindCount = 26;
    if (draw->second) {
        if (_surfaces[@(draw->color_source)] || !draw->uniform_image) return NO;
        G3Draw attachment = *draw;
        attachment.address = draw->second;
        second = [self surface:&attachment];
        if (!second || second == target) return NO;
        MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:target.pixelFormat
                                                            width:target.width height:target.height mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        image = [_device newTextureWithDescriptor:desc];
        if (!image) return NO;
        [image replaceRegion:MTLRegionMake2D(0,0,target.width,target.height) mipmapLevel:0
                   withBytes:draw->uniform_image bytesPerRow:target.width*4];
        memcpy(data.color,draw->vertex_params,sizeof(draw->vertex_params));
        data.sizes[1] = sizeof(draw->vertex_params);
        vertexData = [_device newBufferWithBytes:&data length:sizeof(data) options:MTLResourceStorageModeShared];
        vertexTable = [_device newArgumentTableWithDescriptor:layout error:error];
        if (!vertexTable || !vertexData) return NO;
        [vertexTable setAddress:vertexData.gpuAddress atIndex:0];
        [vertexTable setAddress:vertexData.gpuAddress+768 atIndex:1];
        [vertexTable setAddress:vertexData.gpuAddress+768 atIndex:2];
        [vertexTable setAddress:vertexData.gpuAddress+1280 atIndex:25];
        [vertexTable setAddress:vertexData.gpuAddress+1536 atIndex:3];
        layout.maxTextureBindCount = 1;
    } else if (draw->post_inputs) {
        id<MTLTexture> previous = _surfaces[@(draw->color_source)];
        if (!previous || previous.pixelFormat != MTLPixelFormatBGRA8Unorm_sRGB ||
            previous.width != draw->tex_width || previous.height != draw->tex_height ||
            previous.sampleCount != 1 || !_sampler || (mask && !_pointSampler)) return NO;
        // Source descriptors request unorm. The guest shader performs its own transfer function.
        image = [previous newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm];
        if (!image) return NO;
        sampler = _sampler;
        layout.maxTextureBindCount = layout.maxSamplerStateBindCount = draw->post_inputs;
    } else if (draw->texture) {
        if (![self prepareImage:draw]) return NO;
        image = _images[draw->tex_format==35];
        sampler = _sampler;
        layout.maxTextureBindCount = 1;
        layout.maxSamplerStateBindCount = 1;
    } else if (draw->input_z) {
        if (![self resolveDepth:draw error:error]) return NO;
        image = _depthPlane;
        sampler = _pointSampler;
        layout.maxTextureBindCount = layout.maxSamplerStateBindCount = 2;
        G3Draw attachment = {.address=draw->output_z, .width=draw->width, .height=draw->height,
                             .depth_samples=1, .stencil_address=draw->stencil_address};
        z = [self surface:&attachment];
        if (!z) return NO;
    }
    id<MTL4ArgumentTable> table = [_device newArgumentTableWithDescriptor:layout error:error];
    id<MTLResidencySet> resources = [_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:error];
    id<MTL4CommandAllocator> allocator = [_device newCommandAllocator];
    id<MTL4CommandBuffer> commands = [_device newCommandBuffer];
    if (!constants || !table || !resources || !allocator || !commands) return NO;
    [table setAddress:constants.gpuAddress atIndex:0];
    [table setAddress:constants.gpuAddress + 768 atIndex:1];
    [table setAddress:constants.gpuAddress + 768 atIndex:2];
    [table setAddress:constants.gpuAddress + 1280 atIndex:25];
    if (image) {
        [table setAddress:constants.gpuAddress + 1536 atIndex:3];
        [table setTexture:image.gpuResourceID atIndex:0];
        if (sampler) [table setSamplerState:sampler.gpuResourceID atIndex:0];
        if (mask) {
            [table setTexture:mask.gpuResourceID atIndex:1];
            [table setSamplerState:_pointSampler.gpuResourceID atIndex:1];
            [resources addAllocation:mask];
        }
        if (second) {
            [resources addAllocation:vertexData];
            [resources addAllocation:second];
        }
        if (z) {
            [table setTexture:_maskPlane.gpuResourceID atIndex:1];
            [table setSamplerState:sampler.gpuResourceID atIndex:1];
            [resources addAllocation:_maskPlane];
            [resources addAllocation:z];
        }
        [resources addAllocation:image.parentTexture ?: image];
    }
    [resources addAllocation:constants];
    [resources addAllocation:target];
    [resources commit];
    [commands beginCommandBufferWithAllocator:allocator];
    [commands useResidencySet:resources];
    MTL4RenderPassDescriptor *pass = [MTL4RenderPassDescriptor new];
    pass.colorAttachments[0].texture = target;
#if TARGET_OS_OSX
    // A missed pixel remains bright magenta, even on a zero-filled allocation.
    pass.colorAttachments[0].clearColor = MTLClearColorMake(1,0,1,1);
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
#else
    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
#endif
    if (draw->texture || draw->post_blend) pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
    if (second) {
        pass.colorAttachments[1].texture = second;
        pass.colorAttachments[1].loadAction = MTLLoadActionDontCare;
        pass.colorAttachments[1].storeAction = MTLStoreActionStore;
    }
    if (z) {
        pass.depthAttachment.texture = pass.stencilAttachment.texture = z;
        pass.depthAttachment.loadAction = MTLLoadActionDontCare;
        pass.stencilAttachment.loadAction = draw->input_stencil ? MTLLoadActionDontCare : MTLLoadActionLoad;
        pass.depthAttachment.storeAction = pass.stencilAttachment.storeAction = MTLStoreActionStore;
    }
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTL4RenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
    if (!encoder) { [commands endCommandBuffer]; return NO; }
    [encoder setRenderPipelineState:pipeline];
    [encoder setArgumentTable:vertexTable ?: table atStages:MTLRenderStageVertex];
    [encoder setArgumentTable:table atStages:MTLRenderStageFragment];
    [encoder setViewport:(MTLViewport){0,0,target.width,target.height,0,1}];
    // A GCN rect list supplies three corners. For this procedural VS,
    // vertex_id 3 generates the missing top-right corner.
    if (z) {
        [encoder setDepthStencilState:draw->input_stencil ? _writeDepth : _writeDepthOnly];
        [encoder setStencilReferenceValue:draw->stencil];
    }
    if (image) [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    else [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [encoder endEncoding];
    [commands endCommandBuffer];
    NSArray *inFlight = @[allocator,commands,table,resources,constants,target,pipeline,(id)sampler ?: pipeline,image ?: target,z ?: target,
                          mask ?: _maskPlane ?: target,second ?: target,vertexData ?: constants,vertexTable ?: table];
    if (![self submit:commands retaining:inFlight error:error]) return NO;
    if (slot<16) {
        if (draw->texture) _texturedSlots |= 1u<<slot;
        else _texturedSlots &= ~(1u<<slot);
    }
#if TARGET_OS_OSX
    if (slot==16) {
        if (draw->post_inputs) self.postPasses++;
        printf("Metal 4 offscreen pass %ux%u format=%#x outputs=%d\n",draw->width,draw->height,draw->format,second ? 2 : 1);
    } else if (draw->texture && !_verifiedImage) {
        NSUInteger count = target.width*target.height;
        NSMutableData *pixels = [NSMutableData dataWithLength:count*4];
        [target getBytes:pixels.mutableBytes bytesPerRow:4*target.width
              fromRegion:MTLRegionMake2D(0,0,target.width,target.height) mipmapLevel:0];
        const uint8_t *bgra = pixels.bytes;
        int lo=255,hi=0;
        for (NSUInteger k=0;k<count;k++) {
            lo=MIN(lo,bgra[k*4+2]);
            hi=MAX(hi,bgra[k*4+2]);
        }
        if (hi-lo>20) {
            printf("Metal 4 texture readback: slot=%u pixels=%lu red range %d..%d\n",slot,(unsigned long)count,lo,hi);
            self.firstFrame = pixels;
            _verifiedImage = YES;
        }
    } else if (!draw->texture && !_verifiedClear[slot] &&
               !(draw->color[0] | draw->color[1] | draw->color[2] | draw->color[3])) {
        NSUInteger count = target.width*target.height;
        NSMutableData *pixels = [NSMutableData dataWithLength:count*4];
        [target getBytes:pixels.mutableBytes bytesPerRow:4*target.width
              fromRegion:MTLRegionMake2D(0,0,target.width,target.height) mipmapLevel:0];
        const uint32_t *bgra = pixels.bytes;
        for (NSUInteger k=0;k<count;k++) if (bgra[k]) {
            NSLog(@"Unwritten guest pixel %lu: %x",(unsigned long)k,bgra[k]);
            return NO;
        }
        _verifiedClear[slot] = YES;
        printf("Metal 4 guest readback: slot=%u pixels=%lu BGRA=0\n",slot,(unsigned long)count);
    }
#endif
    return YES;
}

static int drawGuest(void *context, unsigned slot, const G3Draw *draw) {
    @autoreleasepool {
        G3Screen *screen = (__bridge G3Screen *)context;
        NSError *error = nil;
        BOOL ok = [screen drawGuest:draw slot:slot error:&error];
        if (!ok) NSLog(@"Metal 4 draw failed: %@",error);
        return ok;
    }
}

#ifdef GOW3_IOS_PLAY
// The exported image returns to the game's render queue after this callback.
// Give the main thread an immutable image that lives through drawable feedback.
static int presentMetal(void *context, void *texture) {
    G3Screen *screen = (__bridge G3Screen *)context;
    id<MTLTexture> image = (__bridge id<MTLTexture>)texture;
    if (image.device.registryID != screen.device.registryID || image.pixelFormat != MTLPixelFormatBGRA8Unorm ||
        image.width != 1280 || image.height != 720) return 0;
    MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:image.pixelFormat
        width:image.width height:image.height mipmapped:NO];
    desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
#if TARGET_OS_OSX
    desc.storageMode = MTLStorageModeShared;
#else
    desc.storageMode = MTLStorageModePrivate;
#endif
    id<MTLTexture> frame = [screen.device newTextureWithDescriptor:desc];
    if (!frame) return 0;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block NSError *failed = nil;
    NSError *error = nil;
    BOOL submitted = [screen renderSource:image target:frame drawable:nil completion:^(NSError *problem) {
        failed = problem;
        dispatch_semaphore_signal(done);
    } error:&error];
    if (!submitted || dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC)) || failed) {
        NSLog(@"Metal 4 game pass failed: %@",error ?: failed);
        return 0;
    }
#if TARGET_OS_OSX
    extern void g3_host_frame(id<MTLTexture>);
    g3_host_frame(frame);
#else
    screen.gameFrame = frame;
    void (^callback)(BOOL) = screen.frameAvailable;
    if (callback) dispatch_async(dispatch_get_main_queue(),^{ callback(YES); });
#endif
    return 1;
}
#endif

- (G3Display)display {
    G3Display result = {(__bridge void *)self, 1280, 720, resizeOutput, registerTargets, drawGuest, flip, 0};
#ifdef GOW3_IOS_PLAY
    result.present = presentMetal;
#endif
    return result;
}

- (instancetype)init {
    if ((self = [super init])) {
        _device = MTLCreateSystemDefaultDevice();
        if ([_device supportsFamily:MTLGPUFamilyMetal4]) _queue = [_device newMTL4CommandQueue];
    }
    return self;
}

- (BOOL)prepare:(NSDictionary *)assets error:(NSError **)error {
    if (!_queue) return NO;
    _guest = library(_device, assets[@"library"], error);
    if (!_guest || ![assets[@"programs"] count]) return NO;
    NSSet *names = [NSSet setWithArray:_guest.functionNames];
    for (NSDictionary *entry in assets[@"programs"]) {
        if (![names containsObject:entry[@"function"]]) return NO;
    }
    MTKTextureLoader *loader = [[MTKTextureLoader alloc] initWithDevice:_device];
#ifdef GOW3_IOS_PLAY
    NSData *cover = assets[@"art"];
    if (cover.length) {
        _texture = [loader newTextureWithData:cover options:@{MTKTextureLoaderOptionSRGB:@NO} error:nil];
    }
    if (!_texture) {
        // Some data-only packs omit the cover. Show a neutral launch surface.
        MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:1 height:1 mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        _texture = [_device newTextureWithDescriptor:desc];
        uint32_t color = 0xff0b0b0b;
        [_texture replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 withBytes:&color bytesPerRow:4];
    }
#else
    _texture = [loader newTextureWithData:assets[@"art"]
                                options:@{MTKTextureLoaderOptionSRGB:@NO} error:error];
#endif
    if (!_texture) return NO;
    id<MTLLibrary> screen = library(_device, assets[@"display"], error);
    if (!screen) return NO;
    id<MTL4Compiler> compiler = [_device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:error];
    if (!compiler) return NO;
    _compiler = compiler;
    _pipelines = [NSMutableDictionary dictionary];
    _surfaces = [NSMutableDictionary dictionary];
    _stencilAddresses = [NSMutableDictionary dictionary];
    MTL4ComputePipelineDescriptor *compute = [MTL4ComputePipelineDescriptor new];
    compute.computeFunctionDescriptor = function(screen,@"g3_read_depth");
    _resolve = [compiler newComputePipelineStateWithDescriptor:compute compilerTaskOptions:nil error:error];
    if (!_resolve) return NO;
    MTL4RenderPipelineDescriptor *desc = [MTL4RenderPipelineDescriptor new];
    desc.vertexFunctionDescriptor = function(screen, @"g3_screen_vertex");
    desc.fragmentFunctionDescriptor = function(screen, @"g3_screen_fragment");
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    desc.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
    _pipeline = [compiler newRenderPipelineStateWithDescriptor:desc compilerTaskOptions:nil error:error];
    return _pipeline != nil;
}

// Each on-demand draw owns its allocator, bindings and residency set until
// the queue returns feedback. Rotation can submit another draw in flight.
- (BOOL)render:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable
    completion:(void (^)(NSError *))completion error:(NSError **)error {
#ifdef GOW3_IOS_PLAY
    id<MTLTexture> source = self.showVideo ? self.gameFrame : _texture;
#else
    id<MTLTexture> source = self.showVideo ? _video : _texture;
#endif
    return [self renderSource:source target:target drawable:drawable completion:completion error:error];
}

- (BOOL)renderSource:(id<MTLTexture>)source target:(id<MTLTexture>)target drawable:(id<CAMetalDrawable>)drawable
    completion:(void (^)(NSError *))completion error:(NSError **)error {
    if (!_pipeline || !source || !target.width || !target.height) return NO;
    float aspect = ((float)target.width / target.height) * (float)source.height / source.width;
    float crop[] = {fminf(1,aspect), fminf(1,1/aspect)};
    id<MTLBuffer> uv = [_device newBufferWithBytes:crop length:sizeof(crop) options:MTLResourceStorageModeShared];
    if (!uv) return NO;
    MTL4ArgumentTableDescriptor *layout = [MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount = 1;
    layout.maxTextureBindCount = 1;
    id<MTL4ArgumentTable> table = [_device newArgumentTableWithDescriptor:layout error:error];
    if (!table) return NO;
    [table setAddress:uv.gpuAddress atIndex:0];
    [table setTexture:source.gpuResourceID atIndex:0];

    id<MTLResidencySet> resources = [_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new]
                                                                    error:error];
    if (!resources) return NO;
    [resources addAllocation:uv];
    [resources addAllocation:source];
    if (!drawable) [resources addAllocation:target];
    [resources commit];
    id<MTL4CommandAllocator> allocator = [_device newCommandAllocator];
    id<MTL4CommandBuffer> commands = [_device newCommandBuffer];
    if (!allocator || !commands || (drawable && !drawable.layer.residencySet)) return NO;
    [commands beginCommandBufferWithAllocator:allocator];
    [commands useResidencySet:resources];
    if (drawable) [commands useResidencySet:drawable.layer.residencySet];
    MTL4RenderPassDescriptor *pass = [MTL4RenderPassDescriptor new];
    pass.colorAttachments[0].texture = target;
    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTL4RenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
    if (!encoder) {
        [commands endCommandBuffer];
        return NO;
    }
    [encoder setRenderPipelineState:_pipeline];
    [encoder setArgumentTable:table atStages:MTLRenderStageVertex | MTLRenderStageFragment];
    [encoder setViewport:(MTLViewport){0, 0, target.width, target.height, 0, 1}];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [encoder endEncoding];
    [commands endCommandBuffer];

    MTL4CommitOptions *options = [MTL4CommitOptions new];
    NSArray *inFlight = @[allocator, commands, table, resources, uv, source, target, _pipeline];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        (void)inFlight;
        completion(feedback.error);
    }];
    if (drawable) [_queue waitForDrawable:drawable];
    const id<MTL4CommandBuffer> batch[] = {commands};
    [_queue commit:batch count:1 options:options];
    if (drawable) {
        [_queue signalDrawable:drawable];
        [drawable present];
    }
    return YES;
}

- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size {
    requestDraw(view);
}

- (void)drawInMTKView:(MTKView *)view {
    if (view.drawableSize.height < 1 || view.drawableSize.width < 1) return;
    id<CAMetalDrawable> drawable = view.currentDrawable;
    if (!drawable) {
        if (view.window) requestDraw(view);
        return;
    }
    void (^done)(BOOL) = self.presented;
    self.presented = nil;
    void (^finish)(NSError *) = ^(NSError *error) {
        if (error) NSLog(@"Metal 4: %@", error);
        if (done) dispatch_async(dispatch_get_main_queue(), ^{ done(!error); });
    };
    NSError *error = nil;
    if (![self render:drawable.texture drawable:drawable completion:finish error:&error]) {
        finish(error ?: [NSError errorWithDomain:@"GOW3.Metal4" code:1 userInfo:nil]);
    }
}
@end

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Metal/Metal.h>

extern int runtime_memory_metal_matches_pixels32(uintptr_t address,size_t span,const uint32_t *map,
                                                 unsigned width,unsigned height,const uint8_t *pixels,size_t pitch);

// One completed mode-14 transfer. The serial producer clears this record
// before reusing its destination buffer or replacing the offset table.
typedef struct {
    uintptr_t address;
    uint64_t generation;
    unsigned width,height,pitch;
    NSData *__strong offsets;
} G3TransferSample;

static inline id<MTLTexture> g3TransferSampleView(G3TransferSample *last,id<MTLBuffer> __strong *storage,
                                                 MTLTextureDescriptor *desc,uintptr_t address,
                                                 uint64_t generation,unsigned pitch,unsigned span) {
    if (!last->address || last->address!=address || generation!=last->generation || (generation&1) ||
        last->width!=desc.width || last->height!=desc.height || pitch!=last->pitch ||
        desc.textureType!=MTLTextureType2D || desc.mipmapLevelCount!=1 ||
        desc.pixelFormat!=MTLPixelFormatRGBA8Unorm ||
        last->offsets.length!=desc.width*desc.height*4) return nil;
    id<MTLBuffer> buffer=*storage;
    const size_t row=(size_t)pitch*4;
    NSUInteger align=[buffer.device minimumLinearTextureAlignmentForPixelFormat:desc.pixelFormat];
    if (!align || row%align || !buffer.contents || row*desc.height>buffer.length ||
        !runtime_memory_metal_matches_pixels32(address,span,last->offsets.bytes,last->width,last->height,
                                                buffer.contents,row)) return nil;
    id<MTLTexture> view=[buffer newTextureWithDescriptor:desc offset:0 bytesPerRow:row];
    if (view) {
        // Transfer ownership to the immutable sample. A later transfer
        // must not overwrite it while a recorded draw still holds it.
        *storage=nil;
        last->address=0;
    }
    return view;
}

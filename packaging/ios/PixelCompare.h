// SPDX-License-Identifier: GPL-2.0-or-later
// Benchmark-only full-frame comparison after GPU completion.
#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <string.h>

@interface G3PixelCompare : NSObject {
    NSMutableData *_previous, *_scratch;
    NSUInteger _width, _height;
}
- (BOOL)compare:(id<MTLTexture>)image different:(BOOL *)different direct:(BOOL *)direct;
@end

@implementation G3PixelCompare
- (BOOL)compare:(id<MTLTexture>)image different:(BOOL *)different direct:(BOOL *)direct {
    if (!image || !different || !direct || image.pixelFormat!=MTLPixelFormatBGRA8Unorm ||
        image.textureType!=MTLTextureType2D || !image.width || !image.height || image.width>NSUIntegerMax/4) return NO;
    NSUInteger row=image.width*4;
    if (row>NSUIntegerMax/image.height) return NO;
    NSUInteger bytes=row*image.height;
    id<MTLBuffer> buffer=image.buffer;
    NSUInteger pitch=image.bufferBytesPerRow,offset=image.bufferOffset;
    BOOL usable=buffer && image.storageMode==MTLStorageModeShared && buffer.storageMode==MTLStorageModeShared &&
        buffer.contents && pitch>=row && offset<=buffer.length &&
        image.height-1<=(NSUIntegerMax-row)/pitch &&
        (image.height-1)*pitch+row<=buffer.length-offset;
    const uint8_t *source=NULL;
    if (usable) source=(const uint8_t *)buffer.contents+offset;
    else {
        if (_scratch.length!=bytes) _scratch=[NSMutableData dataWithLength:bytes];
        if (_scratch.length!=bytes) return NO;
        [image getBytes:_scratch.mutableBytes bytesPerRow:row
             fromRegion:MTLRegionMake2D(0,0,image.width,image.height) mipmapLevel:0];
        source=_scratch.bytes;
        pitch=row;
    }
    BOOL changed=!_previous || _width!=image.width || _height!=image.height || _previous.length!=bytes;
    if (changed) _previous=[NSMutableData dataWithLength:bytes];
    if (_previous.length!=bytes) return NO;
    uint8_t *previous=_previous.mutableBytes;
    if (pitch==row) {
        if (!changed && memcmp(previous,source,bytes)) changed=YES;
        memcpy(previous,source,bytes);
    } else {
        for (NSUInteger y=0;y<image.height;y++) {
            if (!changed && memcmp(previous+y*row,source+y*pitch,row)) changed=YES;
            memcpy(previous+y*row,source+y*pitch,row);
        }
    }
    _width=image.width; _height=image.height;
    *different=changed; *direct=usable;
    return YES;
}
@end

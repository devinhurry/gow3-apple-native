// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Metal/Metal.h>
#include "LiveShader.h"

// No executable CPU pages, generated guest code or platform shader fallback.
// The only compiler here accepts MSL 4.0 and is owned by the Metal 4 device.
static inline id<MTLLibrary> g3LiveLibrary(id<MTL4Compiler> compiler, NSCache *libraries,
                                          G3LiveResult result, NSError **error) {
    NSNumber *key=@(result.token);
    id<MTLLibrary> library=[libraries objectForKey:key];
    if (library) return library;
    MTL4LibraryDescriptor *desc=[MTL4LibraryDescriptor new];
    desc.source=[NSString stringWithUTF8String:result.source];
    MTLCompileOptions *options=[MTLCompileOptions new];
    options.languageVersion=MTLLanguageVersion4_0;
    options.mathMode=MTLMathModeSafe;
    options.mathFloatingPointFunctions=MTLMathFloatingPointFunctionsPrecise;
    desc.options=options;
    library=[compiler newLibraryWithDescriptor:desc error:error];
    if (![library.functionNames containsObject:@"g3_live"]) return nil;
    [libraries setObject:library forKey:key];
    return library;
}

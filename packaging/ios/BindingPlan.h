// SPDX-License-Identifier: GPL-2.0-or-later
// GNM adapter for nxnative ae275e9e054fa90258295a70fed732c6f54fddca:
// dm/gfx/nvn/nvn_refl.h:1-6,32-46 converts shader reflection once to C
// bindings; nvn_mtl.m:4733-4736,8428-8435 consumes them per draw. Metal's
// GNM reflection is different, so these operations translate MTLBinding
// metadata instead. They never contain guest addresses or resource objects.
#pragma once
#include <stdint.h>
#include <stdlib.h>

// Words [192,256) belong to the independent bound-buffer-size table. Reject
// bad guest layouts before writing either its length words or the stack past it.
static inline BOOL g3AuxTextureWord(unsigned base,unsigned buffers,NSUInteger index,unsigned *word) {
    uint64_t start=32ull+base+buffers;
    if (start>=192 || index>=192-start) return NO;
    *word=(unsigned)(start+index);
    return YES;
}

enum { G3BindOther, G3BindConstant, G3BindSSBO, G3BindSpvAlias };
typedef struct {
    NSUInteger index, bufferSize;
    MTLBindingType type;
    MTLBindingAccess access;
    MTLTextureType textureType;
    unsigned number;
    uint8_t nameKind, used;
} G3BindingOp;

// Metal can elide vertex invocations that cannot assemble a primitive.
// An incomplete list can only take that route when the selected Metal
// shader cannot write any bound guest resource. Do not infer constness
// from SPIRV-Cross aliases, a missing reflection result or function names.
static inline BOOL g3IncompleteVertexReadOnly(MTLRenderPipelineReflection *reflection) {
    NSArray<id<MTLBinding>> *bindings=reflection.vertexBindings;
    if (!bindings) return NO;
    for (id<MTLBinding> binding in bindings) {
        if (!binding.isUsed) continue;
        if (binding.access!=MTLBindingAccessReadOnly ||
            (binding.type!=MTLBindingTypeBuffer && binding.type!=MTLBindingTypeTexture &&
             binding.type!=MTLBindingTypeSampler)) return NO;
    }
    return YES;
}

// The returned data and names are immutable. They retain neither the
// reflection objects nor their pipeline, which remains a weak cache key.
static NSArray *g3BindingStagePlan(NSArray<id<MTLBinding>> *bindings) {
    NSUInteger count=bindings.count;
    if (count>SIZE_MAX/sizeof(G3BindingOp)) return nil;
    G3BindingOp *ops=calloc(count ?: 1,sizeof(*ops));
    if (!ops) return nil;
    NSMutableArray<NSString *> *names=[NSMutableArray arrayWithCapacity:count];
    NSUInteger i=0;
    for (id<MTLBinding> binding in bindings) {
        NSString *name=binding.name ?: @"";
        G3BindingOp *op=ops+i++;
        op->index=binding.index;
        op->type=binding.type;
        op->access=binding.access;
        op->used=binding.isUsed;
        if ([name hasPrefix:@"constant_alias_"]) {
            op->nameKind=G3BindConstant;
            op->number=[[name substringFromIndex:15] intValue];
            op->bufferSize=((id<MTLBufferBinding>)binding).bufferDataSize;
        } else if ([name hasPrefix:@"ssbo_"]) {
            op->nameKind=G3BindSSBO;
            op->number=[[name substringFromIndex:5] intValue];
        } else if ([name hasPrefix:@"spvBufferAliasSet0Binding"]) op->nameKind=G3BindSpvAlias;
        if (op->type==MTLBindingTypeTexture) op->textureType=((id<MTLTextureBinding>)binding).textureType;
        [names addObject:[name copy]];
    }
    NSData *data=[NSData dataWithBytesNoCopy:ops length:count*sizeof(*ops) freeWhenDone:YES];
    return @[data,[names copy]];
}

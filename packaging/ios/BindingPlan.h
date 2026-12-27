// SPDX-License-Identifier: GPL-2.0-or-later
// GNM adapter for nxnative ae275e9e054fa90258295a70fed732c6f54fddca:
// dm/gfx/nvn/nvn_refl.h:1-6,32-46 converts shader reflection once to C
// bindings; nvn_mtl.m:4733-4736,8428-8435 consumes them per draw. Metal's
// GNM reflection is different, so these operations translate MTLBinding
// metadata instead. They never contain guest addresses or resource objects.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include "AuxBinding.h"

enum { G3BindOther, G3BindConstant, G3BindSSBO, G3BindSpvAlias };
typedef struct {
    NSUInteger index, bufferSize, nextConstant;
    MTLBindingType type;
    MTLBindingAccess access;
    MTLTextureType textureType;
    unsigned number;
    uint8_t nameKind, used;
} G3BindingOp;

typedef struct {
    NSUInteger count, firstConstant;
    uint32_t unsafeSlots, aliasSlots;
    int auxLayout;
    G3BindingOp ops[];
} G3StagePlan;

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

// The returned data and names are immutable and contain no references
// to the reflection objects or their pipeline.
static NSArray *g3BindingStagePlan(NSArray<id<MTLBinding>> *bindings, int layout) {
    NSUInteger count=bindings.count;
    if (!bindings || (!g3SceneCompatible(layout) && layout!=G3_AUX_GCN) ||
        count>(SIZE_MAX-sizeof(G3StagePlan))/sizeof(G3BindingOp)) return nil;
    size_t bytes=sizeof(G3StagePlan)+count*sizeof(G3BindingOp);
    G3StagePlan *plan=calloc(1,bytes);
    if (!plan) return nil;
    plan->count=count;
    plan->auxLayout=layout;
    NSMutableArray<NSString *> *names=[NSMutableArray arrayWithCapacity:count];
    // Link constant aliases in reflection order, including inactive aliases
    // that still determine the size of an allocation. count ends the list.
    NSUInteger *next=&plan->firstConstant;
    NSUInteger i=0;
    for (id<MTLBinding> binding in bindings) {
        NSString *name=binding.name ?: @"";
        G3BindingOp *op=plan->ops+i++;
        op->index=binding.index;
        op->type=binding.type;
        op->access=binding.access;
        op->used=binding.isUsed;
        if (op->used && op->type==MTLBindingTypeBuffer && !op->index) {
            NSUInteger expected=layout==G3_AUX_SCENE ? G3_AUX_SCENE_SIZE : G3_AUX_GCN_SIZE;
            NSUInteger size=((id<MTLBufferBinding>)binding).bufferDataSize;
            if (layout==G3_AUX_NONE || size!=expected) {
                NSLog(@"Buffer 0 %@ has %lu bytes, AUX layout %d",name,(unsigned long)size,layout);
                free(plan);
                return nil;
            }
        }
        // A writable SPIRV-Cross alias must always get a private snapshot.
        if (op->used && op->type==MTLBindingTypeBuffer && op->access!=MTLBindingAccessReadOnly &&
            op->index && op->index<=12)
            plan->unsafeSlots|=1u<<(op->index-1);
        if ([name hasPrefix:@"constant_alias_"]) {
            *next=i-1;
            next=&op->nextConstant;
            op->nameKind=G3BindConstant;
            op->number=[[name substringFromIndex:15] intValue];
            op->bufferSize=((id<MTLBufferBinding>)binding).bufferDataSize;
        } else if ([name hasPrefix:@"ssbo_"]) {
            op->nameKind=G3BindSSBO;
            op->number=[[name substringFromIndex:5] intValue];
        } else if ([name hasPrefix:@"spvBufferAliasSet0Binding"]) op->nameKind=G3BindSpvAlias;
        // An active reflected alias will replace the default address before
        // this stage draws. Keep inactive aliases for allocation sizing only.
        if (op->used && op->type==MTLBindingTypeBuffer && op->access==MTLBindingAccessReadOnly &&
            op->index && op->index<=12 && (op->nameKind==G3BindConstant || op->nameKind==G3BindSSBO))
            plan->aliasSlots|=1u<<(op->index-1);
        if (op->type==MTLBindingTypeTexture) op->textureType=((id<MTLTextureBinding>)binding).textureType;
        [names addObject:[name copy]];
    }
    *next=count;
    NSData *data=[NSData dataWithBytesNoCopy:plan length:bytes freeWhenDone:YES];
    return @[data,[names copy]];
}

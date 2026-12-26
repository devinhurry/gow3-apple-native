// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

// A combat blend can first appear minutes after the opaque draw. Only
// speculate from a validated local recipe. Keep the exact functions (including
// live variants), layouts and all other attachments. Never change a draw.
static inline NSArray *g3CombatBlendRecipe(NSArray *row) {
    if (row.count!=2 || ![row[0] hasPrefix:@"indexed/"]) return nil;
    NSArray *state=row[1], *vs=state[0], *ps=state[1], *misc=state[2], *colors=state[3];
    if ([vs[0] intValue]!=1 || [misc[0] intValue]!=2 ||
        [misc[5] intValue]!=MTLPrimitiveTopologyClassTriangle || ![misc[11] boolValue]) return nil;
    NSString *name=vs[1];
    if ([name hasPrefix:@"clip_g3_3ea8243d8634f5c0_"]) {
        if ([ps[0] intValue]!=0 || ![ps[1] hasPrefix:@"g3_3ea8243dc299f63d_"]) return nil;
    } else if ([name hasPrefix:@"clip_g3_ae6d8bae8634f5c0_"] ||
               [name hasPrefix:@"clip_g3_a43ce4308634f5c0_"]) {
        if ([ps[0] intValue]!=2) return nil;
    } else return nil;
    NSArray *color=colors[0];
    if (![color isEqual:@[@(MTLPixelFormatBGRA8Unorm_sRGB), @(MTL4BlendStateDisabled),
                          @(MTLBlendFactorOne), @(MTLBlendFactorZero), @(MTLBlendOperationAdd),
                          @(MTLBlendFactorOne), @(MTLBlendFactorZero), @(MTLBlendOperationAdd),
                          @(MTLColorWriteMaskAll)]]) return nil;
    NSMutableArray *blend=[color mutableCopy];
    blend[1]=@(MTL4BlendStateEnabled);
    blend[2]=@(MTLBlendFactorBlendColor);
    blend[3]=@(MTLBlendFactorOneMinusBlendAlpha);
    blend[7]=@(MTLBlendOperationMin);
    NSMutableArray *targets=[colors mutableCopy], *variant=[state mutableCopy];
    targets[0]=[blend copy];
    variant[3]=[targets copy];
    return @[row[0], [variant copy]];
}

// Three infrequent combat draws share the complete render state of this
// common seven-attribute draw. Predict only the function pairs. The cache
// validates both libraries and the full descriptor again before warmup.
static inline NSArray<NSArray *> *g3CombatSharedStateRecipes(NSArray *row) {
    if (row.count!=2 || ![row[0] hasPrefix:@"indexed/"]) return nil;
    NSArray *state=row[1], *vs=state[0], *ps=state[1], *misc=state[2], *colors=state[3];
    // The indexed label can name variant 0 even when the bound fragment
    // function is variant 1. Only the descriptor identifies the functions.
    if (![vs[1] isEqual:@"clip_g3_c4e5d7b8f47d0810_0"] ||
        ![ps[1] isEqual:@"g3_c4e5d7b83a0ef05d_1"] ||
        [vs[0] intValue]!=1 || [ps[0] intValue]!=0 || [misc[0] intValue]!=1 ||
        [misc[5] intValue]!=MTLPrimitiveTopologyClassTriangle || ![misc[11] boolValue]) return nil;
    if (![colors[0] isEqual:@[@(MTLPixelFormatBGRA8Unorm), @(MTL4BlendStateEnabled),
                             @(MTLBlendFactorSourceAlpha), @(MTLBlendFactorOneMinusSourceAlpha),
                             @(MTLBlendOperationAdd), @(MTLBlendFactorZero), @(MTLBlendFactorOne),
                             @(MTLBlendOperationAdd), @(MTLColorWriteMaskAll)]]) return nil;
    const MTLVertexFormat formats[]={MTLVertexFormatFloat2,MTLVertexFormatFloat3,
        MTLVertexFormatFloat2,MTLVertexFormatFloat2,MTLVertexFormatFloat3,
        MTLVertexFormatFloat4,MTLVertexFormatFloat4};
    NSArray *attributes=state[4], *layouts=state[5];
    if (attributes.count!=31 || layouts.count!=31) return nil;
    for (NSUInteger i=0;i<attributes.count;i++) {
        if (i<sizeof(formats)/sizeof(*formats)) {
            if (![attributes[i] isEqual:@[@(formats[i]),@0,@(16+i)]] ||
                ![layouts[16+i] isEqual:@[@48,@(MTLVertexStepFunctionPerVertex),@1]]) return nil;
        } else if ([attributes[i][0] unsignedIntegerValue]!=MTLVertexFormatInvalid) return nil;
    }
    NSArray *pairs=@[
        @[@"clip_g3_1dc8afeb6eadd7fc_0", @"g3_1dc8afebc52c1356_0"],
        @[@"clip_g3_c917cddb4a6cdfe7_0", @"g3_c917cddb861c665f_0"],
        @[@"clip_g3_429f26364ee8cbbf_0", @"g3_429f2636f0f92e7f_1"],
    ];
    NSMutableArray *rows=[NSMutableArray arrayWithCapacity:pairs.count];
    for (NSArray *pair in pairs) {
        NSMutableArray *variant=[state mutableCopy];
        variant[0]=@[@1,pair[0]];
        variant[1]=@[@0,pair[1]];
        NSString *name=[NSString stringWithFormat:@"indexed/%@/%@",pair[0],pair[1]];
        [rows addObject:@[name,[variant copy]]];
    }
    return [rows copy];
}

// Only validated, deduplicated tasks enter this ranking. Estimate demand
// from the number of distinct past descriptors sharing a stage. A pair
// seen on this device outranks a new pairing in the packaged seed.
// Sort indices so descriptors (including live library references) are
// neither decoded again nor modified. Preserve discovery order on ties.
static NSUInteger g3RankWarmTasks(NSMutableArray<NSArray *> *tasks, NSSet *history) {
    NSCountedSet *vertex=[NSCountedSet set], *fragment=[NSCountedSet set];
    for (NSArray *task in tasks) {
        NSArray *row=task[0];
        if (row.count==2 && [history containsObject:row]) {
            [vertex addObject:row[1][0]];
            [fragment addObject:row[1][1]];
        }
    }
    NSMutableArray *rank=[NSMutableArray arrayWithCapacity:tasks.count];
    NSMutableArray *order=[NSMutableArray arrayWithCapacity:tasks.count];
    for (NSArray *task in tasks) {
        NSArray *row=task[0];
        NSUInteger score=[history containsObject:row] ? 2*tasks.count+1 : 0;
        if (row.count==2) {
            score+=[vertex countForObject:row[1][0]]+[fragment countForObject:row[1][1]];
        }
        [rank addObject:@(score)];
        [order addObject:@(order.count)];
    }
    [order sortWithOptions:NSSortStable usingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) {
        return [rank[b.unsignedIntegerValue] compare:rank[a.unsignedIntegerValue]];
    }];
    NSArray *original=[tasks copy];
    NSUInteger moved=0;
    for (NSUInteger i=0;i<tasks.count;i++) {
        NSUInteger from=[order[i] unsignedIntegerValue];
        if (i!=from) { tasks[i]=original[from]; ++moved; }
    }
    return moved;
}

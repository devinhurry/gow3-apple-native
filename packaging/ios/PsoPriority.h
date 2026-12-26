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

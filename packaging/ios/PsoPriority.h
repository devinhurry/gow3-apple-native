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

// Both sets of predictions use the ordinary indexed draw slots.
static inline NSArray *g3CombatDescriptor(NSArray *vs,NSArray *ps,NSArray *misc,NSArray *colors,
                                         const MTLVertexFormat format[9],const unsigned stride[9]) {
    NSMutableArray *attributes=[NSMutableArray array], *layouts=[NSMutableArray array];
    for (NSUInteger j=0;j<31;j++) {
        [attributes addObject:@[@(MTLVertexFormatInvalid),@0,@0]];
        [layouts addObject:@[@0,@(MTLVertexStepFunctionPerVertex),@1]];
    }
    for (NSUInteger j=0;j<9 && format[j];j++) {
        attributes[j]=@[@(format[j]),@0,@(16+j)];
        layouts[16+j]=@[@(stride[j]),@(MTLVertexStepFunctionPerVertex),@1];
    }
    return @[vs,ps,[misc copy],[colors copy],[attributes copy],[layouts copy]];
}

// Three groups of effects first appear together in combat. Express their
// changes relative to the local draw, never reuse a foreign archive or seed.
// The Metal test checks every resulting descriptor against the reviewed
// captures in pso_manifest.tsv, including the actual fragment variants.
static inline void g3CombatEffects(NSMutableArray *rows, NSArray *state) {
    enum { blueMin, opaque, alpha, additive, dualAlpha, rgbMin };
    const MTLVertexFormat pos=MTLVertexFormatFloat3, uv=MTLVertexFormatFloat2,
        packed=MTLVertexFormatShort4Normalized, half4=MTLVertexFormatHalf4, vec=MTLVertexFormatFloat4;
    const struct {
        const char *vertex, *fragment;
        unsigned blend;
        MTLVertexFormat format[9];
        unsigned stride[9];
    } effects[]={
        {"78458896d381d0b6_0","78458896aae103da_0",blueMin,{uv},{8}},
        {"3edcadc3d381d0b6_0","3edcadc394cfdbf7_0",blueMin,{uv},{8}},
        {"b9cf55ed46a92be8_0","b9cf55ed29e6ae57_0",opaque,{pos,uv,packed,packed,vec,vec},{28,8,28,28,28,28}},
        {"7ccdb9c93b2ab6a5_0","7ccdb9c935dbd59c_0",opaque,{pos,packed,vec,vec},{20,20,20,20}},
        {"415316f2d3f8b18c_0","415316f257862c61_0",opaque,{pos,packed,uv,vec,vec},{20,20,8,20,20}},
        {"69c26a5453d588d1_0","69c26a546dd871a8_1",dualAlpha,{pos,packed,uv,vec},{20,20,8,20}},
        {"bcc5c2b90234458f_0","bcc5c2b971b4e3f7_0",additive,{pos,packed,uv,half4,vec,vec},{20,20,16,16,20,20}},
        {"6cba1f93387c2dc6_0","6cba1f9312c8f982_1",additive,{pos,packed,uv,vec,vec},{20,20,8,20,20}},
#if TARGET_OS_OSX
        {"30e354c9bbe4f109_0","30e354c9fa8dbe71_1",rgbMin,
         {pos,MTLVertexFormatHalf2,half4,MTLVertexFormatUChar4Normalized},{16,16,12,12}},
#endif
        {"2b3ca54fa6600ae9_0","2b3ca54f5371257c_0",alpha,{pos,packed,uv,vec,vec},{20,20,8,20,20}},
        {"45ba1f549ca1c413_0","45ba1f5416e28ec2_0",alpha,{uv,pos,uv,uv,vec,vec,pos,vec,vec},{48,48,48,48,48,48,48,48,48}},
    };
    for (NSUInteger i=0;i<sizeof(effects)/sizeof(*effects);i++) {
        NSString *vs=[NSString stringWithFormat:@"clip_g3_%s",effects[i].vertex];
        NSString *ps=[NSString stringWithFormat:@"g3_%s",effects[i].fragment];
        NSMutableArray *misc=[state[2] mutableCopy], *colors=[state[3] mutableCopy];
        NSMutableArray *first=[colors[0] mutableCopy];
        switch (effects[i].blend) {
            case blueMin:
                misc[0]=@2;
                first[2]=first[3]=first[5]=first[6]=@(MTLBlendFactorOne);
                first[4]=first[7]=@(MTLBlendOperationMin);
                first[8]=@(MTLColorWriteMaskBlue);
                break;
            case opaque:
                first[1]=@(MTL4BlendStateDisabled);
                first[2]=first[5]=@(MTLBlendFactorOne);
                first[3]=first[6]=@(MTLBlendFactorZero);
                break;
            case additive: first[3]=@(MTLBlendFactorOne); break;
            case dualAlpha: colors[1]=colors[0]; break;
            case rgbMin:
                first[5]=@(MTLBlendFactorOne);
                first[6]=@(MTLBlendFactorZero);
                first[7]=@(MTLBlendOperationMin);
                first[8]=@(MTLColorWriteMaskRed|MTLColorWriteMaskGreen|MTLColorWriteMaskBlue);
                break;
            case alpha: break;
        }
        colors[0]=[first copy];
        unsigned bank=effects[i].blend==blueMin || effects[i].blend==opaque ? 1 : 0;
        NSArray *desc=g3CombatDescriptor(@[@1,vs],@[@(bank),ps],misc,colors,
                                         effects[i].format,effects[i].stride);
        [rows addObject:@[[NSString stringWithFormat:@"indexed/%@/%@",vs,ps],desc]];
    }
}

// Two vertex layouts share the hero material. The unorm and sRGB candidates
// use one library, the multisample input uses another. The package index
// supplies their actual digests. Only an exact descriptor can hit the cache.
static inline NSArray<NSArray *> *g3HeroRecipes(NSArray<NSString *> *fragments) {
    if (fragments.count!=2) return @[];
    NSMutableArray *rows=[NSMutableArray arrayWithCapacity:4];
    NSArray *misc=@[@2,@0,@0,@1,@1,@(MTLPrimitiveTopologyClassTriangle),@0,@0,@1,
        @(MTL4ShaderReflectionBindingInfo|MTL4ShaderReflectionBufferTypeInfo),@0,@1];
    NSMutableArray *colors=[NSMutableArray arrayWithCapacity:8];
    for (unsigned i=0;i<8;++i)
        [colors addObject:@[@(i ? MTLPixelFormatInvalid : MTLPixelFormatBGRA8Unorm_sRGB),
                            @0,@1,@0,@0,@1,@0,@0,@(MTLColorWriteMaskAll)]];
    for (unsigned variant=0;variant<2;++variant) {
        NSString *vs=[NSString stringWithFormat:@"clip_g3_3e8ae3f5a3a4414c_%u",variant];
        const MTLVertexFormat format[9]={MTLVertexFormatFloat3,MTLVertexFormatFloat2,
            MTLVertexFormatShort4Normalized,MTLVertexFormatShort4Normalized,
            variant ? MTLVertexFormatFloat4 : MTLVertexFormatFloat3,
            MTLVertexFormatUChar4Normalized,MTLVertexFormatShort4};
        const unsigned stride[9]={40,variant ? 8 : 20,40,40,variant ? 40 : 20,40,40};
        for (NSString *digest in fragments) {
            NSArray *desc=g3CombatDescriptor(@[@1,vs],@[@3,digest],misc,colors,format,stride);
            [rows addObject:@[[NSString stringWithFormat:@"indexed/%@/g3_live",vs],desc]];
        }
    }
    return rows;
}

// Require a known local seven-attribute draw before predicting any effects.
static inline NSArray<NSArray *> *g3CombatSharedStateRecipes(NSArray *row) {
    if (row.count!=2 || ![row[0] hasPrefix:@"indexed/"]) return nil;
    NSArray *state=row[1], *vs=state[0], *ps=state[1], *misc=state[2], *colors=state[3];
    // The indexed label can name variant 0 even when the bound fragment
    // function is variant 1. Only the descriptor identifies the functions.
    if (![vs[1] isEqual:@"clip_g3_c4e5d7b8f47d0810_0"] ||
        ![ps[1] isEqual:@"g3_c4e5d7b83a0ef05d_1"] ||
        [vs[0] intValue]!=1 || [ps[0] intValue]!=0 || colors.count!=8 ||
        ![misc isEqual:@[@1,@0,@0,@1,@1,@(MTLPrimitiveTopologyClassTriangle),@0,@0,@1,@1,@0,@1]]) return nil;
    for (NSUInteger i=1;i<colors.count;i++)
        if (![colors[i] isEqual:@[@0,@0,@1,@0,@0,@1,@0,@0,@15]]) return nil;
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
    NSMutableArray *rows=[NSMutableArray arrayWithCapacity:pairs.count+10];
    for (NSArray *pair in pairs) {
        NSMutableArray *variant=[state mutableCopy];
        variant[0]=@[@1,pair[0]];
        variant[1]=@[@0,pair[1]];
        NSString *name=[NSString stringWithFormat:@"indexed/%@/%@",pair[0],pair[1]];
        [rows addObject:@[name,[variant copy]]];
    }
    g3CombatEffects(rows,state);
    return [rows copy];
}

// An archive index saves compilation but not creation of the Metal object.
// Realize these descriptors even when the archive already has their keys.
static inline BOOL g3WarmArchivedTask(NSArray *task, NSUInteger admitted, NSSet<NSString *> *warmKeys) {
    if (admitted<128 || [warmKeys containsObject:task[1]]) return YES;
    NSArray *row=task[0], *d=row[1];
    if (row.count==3) return [d[1][0] intValue]==3;
    return [d[0][0] intValue]>=2 || [d[1][0] intValue]>=2;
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

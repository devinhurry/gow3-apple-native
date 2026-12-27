// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#include "PrePlayGraphics.h"

static NSString *const G3SamplesKey=@"G3PrePlaySamples";

static inline G3PlayQuality g3MobileQuality(NSUserDefaults *defaults) {
    G3PlayQuality quality=g3LaunchQuality();
    id samples=[defaults objectForKey:G3SamplesKey];
    if ([samples isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)samples)!=CFBooleanGetTypeID() &&
        ([samples isEqual:@1] || [samples isEqual:@2]))
        quality.singleSample=[samples isEqual:@1];
    for (unsigned i=0;i<G3EffectCount;++i) {
        id value=[defaults objectForKey:@(g3EffectKeys[i])];
        if ([value isKindOfClass:NSNumber.class] && CFGetTypeID((__bridge CFTypeRef)value)==CFBooleanGetTypeID())
            quality.enabled[i]=[value boolValue];
    }
    return quality;
}

static inline void g3ResetMobileQuality(NSUserDefaults *defaults) {
    [defaults removeObjectForKey:G3SamplesKey];
    for (unsigned i=0;i<G3EffectCount;++i) [defaults removeObjectForKey:@(g3EffectKeys[i])];
}

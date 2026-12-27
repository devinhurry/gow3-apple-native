// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>

// The GNM descriptor still says 2D MSAA. SPIRV-Cross emits a read at
// gl_SampleID modulo the sample count. With a single physical sample the
// exact same texel is read at mip zero. Keep coordinates and swizzles.
// Reject another spelling or access pattern instead of treating a sample
// number as a mip level.
static inline NSString *g3SingleSampleMSL(NSString *source) {
    if (![source containsString:@"texture2d_ms<"]) return source;
    static NSString *const prefix=@"texture2d_ms<float> ";
    NSMutableString *result=[source mutableCopy];
    for (;;) {
        NSRange start=[result rangeOfString:@"texture2d_ms<"];
        if (start.location==NSNotFound) return result;
        NSRange rest=NSMakeRange(start.location,result.length-start.location);
        if ([result rangeOfString:prefix options:NSAnchoredSearch range:rest].location==NSNotFound)
            return nil;
        NSUInteger pos=start.location+prefix.length;
        NSRange nameEnd=[result rangeOfString:@" " options:0 range:NSMakeRange(pos,result.length-pos)];
        if (nameEnd.location==NSNotFound || nameEnd.location<=pos) return nil;
        NSString *name=[result substringWithRange:NSMakeRange(pos,nameEnd.location-pos)];
        if (![name hasPrefix:@"fs_img"]) return nil;
        NSString *read=[@" " stringByAppendingString:[name stringByAppendingString:@".read("]];
        NSString *sample=[NSString stringWithFormat:@", gl_SampleID %% uint(%@.get_num_samples()))",name];
        NSUInteger reads=[result componentsSeparatedByString:read].count-1;
        if (!reads || [result replaceOccurrencesOfString:sample withString:@", 0u)"
                         options:0 range:NSMakeRange(0,result.length)]!=reads) return nil;
        [result replaceCharactersInRange:NSMakeRange(start.location,prefix.length)
                               withString:@"texture2d<float, access::read> "];
    }
}

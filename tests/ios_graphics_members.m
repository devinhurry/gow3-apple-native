// SPDX-License-Identifier: GPL-2.0-or-later
#import "Volumes.h"
#import <Foundation/Foundation.h>
#include <assert.h>

int main(int argc,const char **argv) { @autoreleasepool {
    assert(argc==9);
    NSDictionary *pins=[NSDictionary dictionaryWithContentsOfFile:@(argv[1])];
    NSURL *rom=[NSURL fileURLWithPath:@(argv[2])];
    NSString *problem=nil;
    NSURL *good=[NSURL fileURLWithPath:@(argv[3])];
    assert(G3VerifyGraphicsCandidate(good,pins));
    assert(G3ReadVolumes(rom,good,pins,&problem));
    // Corrupt native and recipe bytes preserve size, package index, and label.
    for(unsigned i=4;i<=5;i++) {
        NSURL *bad=[NSURL fileURLWithPath:@(argv[i])];
        assert(G3ProbeVolume(bad,pins)==G3VolumeMatchingGraphics);
        assert(!G3ReadVolumes(rom,bad,pins,&problem));
    }
    NSURL *badSeed=[NSURL fileURLWithPath:@(argv[6])];
    assert(G3ProbeVolume(badSeed,pins)==G3VolumeMatchingGraphics);
    assert(!G3VerifyGraphicsCandidate(badSeed,pins));
    assert(!G3ReadVolumes(rom,badSeed,pins,&problem));
    assert(!G3VerifyGraphicsCandidate([NSURL fileURLWithPath:@(argv[7])],pins));
    NSMutableDictionary *partial=[pins mutableCopy];
    partial[@"graphics_integrity"]=@{@"version":@1};
    assert(!G3VerifyGraphicsCandidate(good,partial));
    assert(!G3ReadVolumes(rom,good,partial,&problem));
    [partial removeObjectForKey:@"graphics_integrity"]; // legacy full SHA fallback
    assert(G3ReadVolumes(rom,good,partial,&problem));
    assert(!G3ReadVolumes(rom,[NSURL fileURLWithPath:@(argv[8])],partial,&problem));
    puts("signed graphics member fixture PASS");
    return 0;
}}

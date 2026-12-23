// SPDX-License-Identifier: GPL-2.0-or-later
// Test actual draw table shadow with spy Objective-C selectors, no GPU.
#import <Foundation/Foundation.h>
#import "DrawState.h"
#import "PassPlanner.h"
#import "PostArguments.h"
#import "BindingPlan.h"
#include <assert.h>
static uint64_t gen=2;
uint64_t runtime_memory_metal_generation(void) { return gen; }
@interface Spy:NSObject
@property NSUInteger writes,width,height;
@end
@implementation Spy
- (void)setTexture:(MTLResourceID)value atIndex:(NSUInteger)index { (void)value; (void)index; _writes++; }
- (void)setSamplerState:(MTLResourceID)value atIndex:(NSUInteger)index { [self setTexture:value atIndex:index]; }
@end
int main(void) { @autoreleasepool {
    Spy *v=[Spy new],*f=[Spy new],*a=[Spy new],*b=[Spy new];
    id<MTL4ArgumentTable> vt=(id)v,ft=(id)f;
    MTLResourceID rid={42};
    g3PrepareDraw(YES,vt,ft,nil);
    assert(g3TableImage(vt,1,rid,NO,a) && !g3TableImage(vt,1,rid,NO,a));
    assert(g3TableImage(vt,1,rid,NO,b) && v.writes==1);
    assert(g3TableImage(ft,1,rid,NO,a) && f.writes==1);
    assert(g3TableImage(vt,1,rid,YES,a) && v.writes==2);
    gen+=2; g3PrepareDraw(NO,vt,ft,nil);
    assert(g3TableImage(vt,1,rid,NO,b) && v.writes==3);
    g3PrepareDraw(YES,vt,ft,nil);
    assert(g3TableImage(vt,1,rid,NO,b) && v.writes==4);
    unsigned word=0;
    assert(g3AuxTextureWord(0,4,2,&word) && word==38);
    assert(g3AuxTextureWord(144,12,3,&word) && word==191);
    assert(!g3AuxTextureWord(144,12,4,&word) && word==191);
    assert(!g3AuxTextureWord(UINT32_MAX,0,0,&word));
    a.width=128; a.height=64;
    assert(g3CanFoldDepth((id)a,(id)a,YES,NO,32,48));
    assert(!g3CanFoldDepth((id)a,(id)a,NO,NO,32,48));
    assert(!g3CanFoldDepth((id)a,(id)b,YES,NO,32,48));
    assert(!g3CanFoldDepth((id)a,(id)a,YES,YES,32,48));
    assert(!g3CanFoldDepth((id)a,(id)a,YES,NO,32,80));
} return 0; }

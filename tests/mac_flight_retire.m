// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import "MetalReplay.h"
#import "QueueOrder.h"
#include <stdatomic.h>
#include <unistd.h>
int runtime_memory_metal_window(uintptr_t a,uint64_t n,uint64_t *p,uint64_t *c) {
    (void)a;(void)n;(void)p;(void)c;return -1;
}
uint64_t runtime_memory_metal_generation(void) {return 2;}
void gow3_ios_post_stop(const char *s) {fprintf(stderr,"stop: %s\n",s); abort();}
@interface G3MetalReplay (Fixture)
- (id<MTLResidencySet>)testRealResidency;
@end
#define CHECK(expr) do {if (!(expr)) {fprintf(stderr,"FAIL %d: %s\n",__LINE__,#expr);return 1;}}while(0)
static _Atomic unsigned ordered;
static int run(BOOL recording) {
    id<MTLDevice> d=MTLCreateSystemDefaultDevice();
    if (![d supportsFamily:MTLGPUFamilyMetal4]) return 77;
    id<MTL4CommandQueue> q=[d newMTL4CommandQueue];
    NSError *err=nil;
    G3MetalReplay *r=[[G3MetalReplay alloc] initWithDevice:d queue:q error:&err];
    CHECK(r && [r enableRecording]==recording);
    id<MTLSharedEvent> gate=[d newSharedEvent];
    [q waitForEvent:gate value:1];
    id<MTLResidencySet> sets[2]={nil,nil};
    id<MTLBuffer> output=[d newBufferWithLength:16 options:MTLResourceStorageModeShared];
    __weak NSObject *weakTokens[2];
    for (unsigned i=0;i<2;i++) @autoreleasepool {
        CHECK([r begin:&err]);
        sets[i]=[r testRealResidency];
        NSObject *t=[NSObject new];weakTokens[i]=t;
        id<MTLBuffer> src=[d newBufferWithLength:16 options:MTLResourceStorageModeShared];
        ((uint32_t *)src.contents)[0]=0x55aa0000+i;
        [r.residency addAllocation:src];[r.residency addAllocation:output];
        id<MTL4ComputeCommandEncoder> e=[r.commands computeCommandEncoder];orderedCompute(e);
        [e copyFromBuffer:src sourceOffset:0 toBuffer:output destinationOffset:i*4 size:4];[e endEncoding];
        [r encoded:@[src,output,t]];
        __weak NSObject *weak=t;
        [r onCompletion:^BOOL{
            return weak!=nil && ((uint32_t *)output.contents)[i]==0x55aa0000+i && atomic_fetch_add(&ordered,1)==i;
        }];
        CHECK([r submit:NO error:&err]);
    }
    CHECK([r afterGPU:^BOOL{return atomic_fetch_add(&ordered,1)==2;} defer:YES reason:G3Submit error:&err]);
    @autoreleasepool {CHECK(weakTokens[0] && weakTokens[1] && sets[0].allocationCount==2 && sets[1].allocationCount==2 && !atomic_load(&ordered));}
    gate.signaledValue=1;
    // No waitFor/submit/begin or idle sweep: only the queue can retire the payload.
    for (unsigned i=0;i<5000;i++) {
        BOOL done;
        @autoreleasepool {done=atomic_load(&ordered)==3 && !weakTokens[0] && !weakTokens[1];}
        if (done) break;
        usleep(1000);
    }
    CHECK(atomic_load(&ordered)==3 && !weakTokens[0] && !weakTokens[1]);
    CHECK(!sets[0].allocationCount && !sets[1].allocationCount);
    CHECK([r afterGPU:^BOOL{return atomic_fetch_add(&ordered,1)==3;} defer:YES reason:G3Submit error:&err]);
    CHECK(atomic_load(&ordered)==4 && !r.commands);
    printf("PASS mode=%d two ordered flights, pending + late notifications, real residency 2->0, no subsequent submit\n",recording);
    return 0;
}
int main(int argc,const char **argv) {@autoreleasepool{return argc==2?run(atoi(argv[1])!=0):2;}}

// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the real Metal 4 presentation ring with two independently gated queues.
#import "QueueOrder.h"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "PresentRing.h"
#import "MetalSubmit.h"
#include <stdio.h>
#include <string.h>

enum { Side = 4, PixelBytes = Side * Side * 4 };

static void fill(id<MTLTexture> texture, uint8_t value) {
    uint8_t bytes[PixelBytes];
    memset(bytes,value,sizeof(bytes));
    [texture replaceRegion:MTLRegionMake2D(0,0,Side,Side) mipmapLevel:0
                 withBytes:bytes bytesPerRow:Side*4];
}

static BOOL isFilled(id<MTLTexture> texture, uint8_t value) {
    uint8_t bytes[PixelBytes];
    [texture getBytes:bytes bytesPerRow:Side*4 fromRegion:MTLRegionMake2D(0,0,Side,Side) mipmapLevel:0];
    for (unsigned i=0;i<sizeof(bytes);i++) if (bytes[i]!=value) return NO;
    return YES;
}

static BOOL copyOn(id<MTL4CommandQueue> queue, id<MTL4CommandBuffer> commands,
                   id<MTL4CommandAllocator> allocator, id<MTLResidencySet> residency,
                   id<MTLTexture> source, id<MTLTexture> destination) {
    if (!queue || !commands || !allocator || !residency || !source || !destination) return NO;
    [commands beginCommandBufferWithAllocator:allocator];
    [commands useResidencySet:residency];
    id<MTL4ComputeCommandEncoder> copy=[commands computeCommandEncoder];
    if (!copy) return NO;
    orderedCompute(copy);
    [copy copyFromTexture:source toTexture:destination];
    [copy endEncoding];
    [commands endCommandBuffer];
    id<MTL4CommandBuffer> batch[]={commands};
    [queue commit:batch count:1];
    return YES;
}

static BOOL publish(G3PresentRing *ring, id<MTL4CommandQueue> game,
                    id<MTLResidencySet> residency, id<MTLTexture> source,
                    G3Picture **result) {
    G3Picture *slot=[ring reserveWrite];
    if (!slot) return NO;
    [ring waitForReaders:slot on:game];
    if (!copyOn(game,slot->cb,slot->allocator,residency,source,slot->tex)) return NO;
    [ring publishOn:game];
    *result=slot;
    return YES;
}

static BOOL readPicture(G3PresentRing *ring, id<MTL4CommandBuffer> commands,
                        id<MTL4CommandAllocator> allocator, id<MTLResidencySet> residency,
                        id<MTLTexture> expected, id<MTLTexture> output) {
    @synchronized(ring) {
        id<MTLTexture> current=[ring current];
        if (current!=expected) return NO;
        G3RingRead selection=[ring readForSource:current];
        if (!selection.ticket) return NO;
        [ring beginRead:selection];
        if (!copyOn(ring->g_pq4,commands,allocator,residency,current,output)) return NO;
        [ring finishRead:selection presenting:NO];
    }
    return YES;
}

// Forward all unmodified operations to a real Metal device. Only the
// requested nth resource creation is denied, no renderer/test switches.
@interface RingFailureDevice : NSObject {
    id<MTLDevice> _device;
    SEL _selector;
    unsigned _remaining;
}
+ (id<MTLDevice>)device:(id<MTLDevice>)device deny:(SEL)selector at:(unsigned)nth;
@end
@implementation RingFailureDevice
+ (id<MTLDevice>)device:(id<MTLDevice>)device deny:(SEL)selector at:(unsigned)nth {
    RingFailureDevice *p=[RingFailureDevice new];
    p->_device=device; p->_selector=selector; p->_remaining=nth;
    return (id)p;
}
- (BOOL)deny:(SEL)selector { return selector==_selector && _remaining && !--_remaining; }
- (id<MTL4CommandQueue>)newMTL4CommandQueueWithDescriptor:(MTL4CommandQueueDescriptor *)descriptor
                                                  error:(NSError **)error {
    return [self deny:_cmd] ? nil : [_device newMTL4CommandQueueWithDescriptor:descriptor error:error];
}
- (id<MTL4CommandBuffer>)newCommandBuffer {
    return [self deny:_cmd] ? nil : [_device newCommandBuffer];
}
- (id<MTLSharedEvent>)newSharedEvent {
    return [self deny:_cmd] ? nil : [_device newSharedEvent];
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor {
    return [self deny:_cmd] ? nil : [_device newTextureWithDescriptor:descriptor];
}
- (id<MTL4CommandAllocator>)newCommandAllocator {
    return [self deny:_cmd] ? nil : [_device newCommandAllocator];
}
@end

static BOOL resourceFailures(id<MTLDevice> device) {
#define REQUIRE(test) do { if (!(test)) { fprintf(stderr,"FAIL ring injection line %d: %s\n",__LINE__,#test); return NO; } } while(0)
    const SEL which[]={@selector(newMTL4CommandQueueWithDescriptor:error:),
        @selector(newCommandBuffer), @selector(newSharedEvent)};
    const NSInteger codes[]={G3RingQueue,G3RingCommandBuffer,G3RingEvent};
    for (unsigned i=0;i<3;i++) {
        NSError *error=nil;
        G3PresentRing *ring=[G3PresentRing new];
        REQUIRE(![ring open:[RingFailureDevice device:device deny:which[i] at:i ? 2 : 1] error:&error]);
        REQUIRE([error.domain isEqualToString:G3PresentRingErrorDomain] && error.code==codes[i]);
        REQUIRE(!ring->g_pq4 && !ring->g_pring_ev && !ring->g_pres_ev && !ring.current);
        REQUIRE(!ring->g_pring[0].cb && !ring->g_pring[1].cb && !ring->g_pring[2].cb);
    }
    G3PresentRing *ring=[G3PresentRing new];
    id<MTL4CommandQueue> game=[device newMTL4CommandQueue];
    REQUIRE(game && [ring open:device]);
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
        width:4 height:4 mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    NSError *error=nil;
    REQUIRE(![ring resize:d device:[RingFailureDevice device:device deny:@selector(newCommandAllocator) at:2] error:&error]);
    REQUIRE([error.domain isEqualToString:G3PresentRingErrorDomain] && error.code==G3RingAllocator);
    REQUIRE(![ring reserveWrite] && !ring->g_pring[0].tex && !ring->g_pring[0].allocator && !ring.current);
    REQUIRE([ring resize:d device:device]);
    [ring publishOn:game];
    id<MTLTexture> published=ring.current;
    id<MTLTexture> original[3]={ring->g_pring[0].tex,ring->g_pring[1].tex,ring->g_pring[2].tex};
    d.width=8;
    error=nil;
    REQUIRE(![ring resize:d device:[RingFailureDevice device:device deny:@selector(newTextureWithDescriptor:) at:3] error:&error]);
    REQUIRE([error.domain isEqualToString:G3PresentRingErrorDomain] && error.code==G3RingTexture);
    REQUIRE(published && ring.current==published && ring->picture==1);
    for (unsigned i=0;i<3;i++) REQUIRE(ring->g_pring[i].tex==original[i] && original[i].width==4);
    puts("PASS: queue/command/event/allocator/texture failures are typed and atomic");
#undef REQUIRE
    return YES;
}

static BOOL exercise(id<MTLDevice> device) {
    id<MTLSharedEvent> gate=[device newSharedEvent];
#define CHECK(expr) do { \
    if (!(expr)) { \
        gate.signaledValue=MAX(gate.signaledValue,20); \
        fprintf(stderr,"FAIL %s:%d: %s\n",__func__,__LINE__,#expr); \
        return NO; \
    } \
} while (0)
    NSError *error=nil;
    G3PresentRing *ring=[G3PresentRing new];
    id<MTL4CommandQueue> game=[device newMTL4CommandQueue];
    CHECK(gate && ring && game && [ring open:device]);
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
        width:Side height:Side mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    CHECK([ring resize:desc device:device]);
    CHECK(![ring current]);
    id<MTLResidencySet> residency=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    CHECK(residency);
    id<MTLTexture> sources[4], outputs[2];
    const uint8_t values[]={0x11,0x55,0x99,0xee};
    for (unsigned i=0;i<4;i++) {
        sources[i]=[device newTextureWithDescriptor:desc];
        CHECK(sources[i]);
        fill(sources[i],values[i]);
        [residency addAllocation:sources[i]];
    }
    for (unsigned i=0;i<2;i++) {
        outputs[i]=[device newTextureWithDescriptor:desc];
        CHECK(outputs[i]);
        fill(outputs[i],0);
        [residency addAllocation:outputs[i]];
    }
    for (unsigned i=0;i<3;i++) [residency addAllocation:ring->g_pring[i].tex];
    [residency commit];
    id<MTL4CommandBuffer> read0=[device newCommandBuffer], read1=[device newCommandBuffer];
    id<MTL4CommandAllocator> alloc0=[device newCommandAllocator], alloc1=[device newCommandAllocator];
    CHECK(read0 && read1 && alloc0 && alloc1);

    G3Picture *first=NULL, *second=NULL, *third=NULL, *fourth=NULL;
    CHECK(publish(ring,game,residency,sources[0],&first));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:1 timeoutMS:5000]);
    CHECK(ring->g_pring_ev.signaledValue==1 && isFilled(first->tex,values[0]));

    // Queue two reads of the same first picture, each behind its own gate.
    // The slot must stay busy until the second read ticket has completed.
    [ring->g_pq4 waitForEvent:gate value:1];
    CHECK(readPicture(ring,read0,alloc0,residency,first->tex,outputs[0]));
    [ring->g_pq4 waitForEvent:gate value:2];
    CHECK(readPicture(ring,read1,alloc1,residency,first->tex,outputs[1]));
    CHECK(first->rawRead==2 && ring->read==2 && ring->g_pres_ev.signaledValue==0);

    CHECK(publish(ring,game,residency,sources[1],&second));
    CHECK(publish(ring,game,residency,sources[2],&third));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:3 timeoutMS:5000]);
    CHECK(ring->g_pring_ev.signaledValue==3 && ring->g_pres_ev.signaledValue==0);
    CHECK(first!=second && first!=third && second!=third);
    CHECK(isFilled(first->tex,values[0]) && isFilled(second->tex,values[1]) &&
          isFilled(third->tex,values[2]));

    CHECK(publish(ring,game,residency,sources[3],&fourth) && fourth==first);
    CHECK(![ring->g_pring_ev waitUntilSignaledValue:4 timeoutMS:75]);
    CHECK(ring->g_pring_ev.signaledValue==3 && ring->g_pres_ev.signaledValue==0);
    CHECK(isFilled(first->tex,values[0]) && isFilled(outputs[0],0) && isFilled(outputs[1],0));

    gate.signaledValue=1;
    CHECK([ring->g_pres_ev waitUntilSignaledValue:1 timeoutMS:5000]);
    CHECK(ring->g_pres_ev.signaledValue==1 && isFilled(outputs[0],values[0]));
    CHECK(![ring->g_pring_ev waitUntilSignaledValue:4 timeoutMS:75]);
    CHECK(ring->g_pring_ev.signaledValue==3 && ring->g_pres_ev.signaledValue==1);
    CHECK(isFilled(first->tex,values[0]) && isFilled(outputs[1],0));

    gate.signaledValue=2;
    CHECK([ring->g_pres_ev waitUntilSignaledValue:2 timeoutMS:5000]);
    CHECK([ring->g_pring_ev waitUntilSignaledValue:4 timeoutMS:5000]);
    CHECK(ring->g_pres_ev.signaledValue==2 && ring->g_pring_ev.signaledValue==4);
    CHECK(isFilled(outputs[0],values[0]) && isFilled(outputs[1],values[0]));
    CHECK(isFilled(first->tex,values[3]) && isFilled(second->tex,values[1]) &&
          isFilled(third->tex,values[2]));
    CHECK(g3PictureBindings(first,sources[0],1.0f,NO,&error));
    id<MTL4ArgumentTable> args=first->args;
    id<MTLResidencySet> set=first->resident;
    id<MTLBuffer> exponent=first->exponent;
    CHECK(args && set && exponent && first->view==sources[0]);
    CHECK(g3PictureBindings(first,sources[0],0.75f,NO,&error));
    CHECK(args==first->args && first->resident==set && first->exponent==exponent);
    CHECK(*(float *)exponent.contents==0.75f);
    CHECK(g3PictureBindings(second,sources[1],1.25f,NO,&error));
    CHECK(second->args!=args && second->exponent!=exponent && *(float *)exponent.contents==0.75f);
    CHECK(g3PictureBindings(first,sources[2],1.0f,NO,&error));
    CHECK(first->view==sources[2] && first->resident!=set && first->args==args);
    // Reuse the exact same mutable guest render target. Queue red->live,
    // live->ring, and green->live without CPU waits between the three.
    // The later overwrite must not contaminate the UI ring's stored copy.
    id<MTL4CommandBuffer> write0=[device newCommandBuffer], write1=[device newCommandBuffer];
    id<MTL4CommandAllocator> liveAlloc0=[device newCommandAllocator], liveAlloc1=[device newCommandAllocator];
    id<MTLTexture> live=[device newTextureWithDescriptor:desc];
    CHECK(write0 && write1 && liveAlloc0 && liveAlloc1 && live);
    [residency addAllocation:live]; [residency commit];
    [game waitForEvent:gate value:3];
    CHECK(copyOn(game,write0,liveAlloc0,residency,sources[0],live));
    G3Picture *saved=NULL;
    CHECK(publish(ring,game,residency,live,&saved));
    CHECK(copyOn(game,write1,liveAlloc1,residency,sources[1],live));
    [game signalEvent:gate value:4];
    CHECK(![ring->g_pring_ev waitUntilSignaledValue:5 timeoutMS:25]);
    gate.signaledValue=3;
    CHECK([gate waitUntilSignaledValue:4 timeoutMS:5000]);
    CHECK(isFilled(saved->tex,values[0]) && isFilled(live,values[1]));

    // Rejected mobile UI commit may not advertise a read ticket (and thus
    // create a game queue wait for a read that was never submitted).
    [alloc0 reset];
    [read0 beginCommandBufferWithAllocator:alloc0]; [read0 endCommandBuffer];
    id<MTL4CommandBuffer> denied[]={read0};
    uint64_t readBefore=ring->read;
    G3RingRead view=[ring readForSource:saved->tex];
    CHECK(view.ticket==5 && !view.detached && !view.enhanced);
    CHECK(!g3CommitMetal4(ring->g_pq4,denied,1,[MTL4CommitOptions new],NO,NULL,
                          ^{ [ring beginRead:view]; },^{ [ring finishRead:view presenting:YES]; }));
    CHECK(ring->read==readBefore && !ring->admitted && g3_mobile_state().gpuPending==0);
    CHECK([ring nextPicture:YES]==4 && [ring nextPicture:NO]==5);
    CHECK(g3_mobile_set_active(true));
    [alloc0 reset];
    [read0 beginCommandBufferWithAllocator:alloc0];
    [read0 useResidencySet:residency];
    id<MTL4ComputeCommandEncoder> resumed=[read0 computeCommandEncoder];
    CHECK(resumed);
    orderedCompute(resumed);
    [resumed copyFromTexture:saved->tex toTexture:outputs[0]];
    [resumed endEncoding]; [read0 endCommandBuffer];
    dispatch_semaphore_t feedback=dispatch_semaphore_create(0);
    __block NSError *readError=nil;
    MTL4CommitOptions *options=[MTL4CommitOptions new];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> f) {
        readError=f.error; dispatch_semaphore_signal(feedback);
    }];
    @synchronized(ring) {
        CHECK(g3CommitMetal4(ring->g_pq4,denied,1,options,NO,NULL,
                             ^{ [ring beginRead:view]; },^{ [ring finishRead:view presenting:YES]; }));
    }
    CHECK([ring->g_pres_ev waitUntilSignaledValue:readBefore+1 timeoutMS:5000]);
    CHECK(!dispatch_semaphore_wait(feedback,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC)));
    CHECK(!readError && isFilled(outputs[0],values[0]));
    CHECK(ring->admitted==5 && [ring nextPicture:YES]==5);
    // If a newer write to the very same storage really precedes a later
    // scanout, the live Mac path must read that newer content.
    G3Picture *afterOverwrite=NULL;
    CHECK(publish(ring,game,residency,live,&afterOverwrite));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:6 timeoutMS:5000]);
    CHECK(isFilled(afterOverwrite->tex,values[1]) && isFilled(saved->tex,values[0]));

    // A completed copy must be readable while later game work is blocked.
    // Publication is still delayed until the producer explicitly allows it.
    G3Picture *ready=[ring reserveWrite];
    CHECK(ready);
    [ring waitForReaders:ready on:game];
    CHECK(copyOn(game,ready->cb,ready->allocator,residency,sources[2],ready->tex));
    [game signalEvent:gate value:5];
    [game waitForEvent:gate value:6];
    [game signalEvent:gate value:7];
    CHECK([gate waitUntilSignaledValue:5 timeoutMS:5000]);
    CHECK([ring current]==afterOverwrite->tex && ring->picture==6);
    [ring publishCompletedWithTemporalReset:NO];
    CHECK(ring->picture==7 && ring->g_pring_ev.signaledValue==7);
    [alloc1 reset];
    CHECK(readPicture(ring,read1,alloc1,residency,ready->tex,outputs[1]));
    BOOL displayed=[ring->g_pres_ev waitUntilSignaledValue:readBefore+2 timeoutMS:1000];
    CHECK(gate.signaledValue==5);
    gate.signaledValue=6;
    CHECK([gate waitUntilSignaledValue:7 timeoutMS:5000]);
    CHECK(displayed && isFilled(outputs[1],values[2]) && ready->rawRead==readBefore+2);
    // Gate the game queue *before* the copy. Only the exact texture whose
    // last resolve has completed may overtake that unrelated submission.
    id<MTLTexture> resolved=sources[3];
    G3ScanoutWrites *writes=[G3ScanoutWrites track:resolved];
    G3Picture *next=[ring reserveWrite];
    CHECK(writes && next && ![G3ScanoutWrites forTexture:sources[0]]);
    BOOL (^onGame)(id<MTL4CommandQueue>)=^BOOL(id<MTL4CommandQueue> queue) { return queue==game; };
    CHECK([ring copyFrom:resolved into:next gameQueue:game submitAndWait:onGame]);
    [writes beginWrite];
    [writes beginWrite];
    CHECK([writes finishWrite]);
    CHECK([ring copyFrom:resolved into:next gameQueue:game submitAndWait:onGame]);
    CHECK([writes finishWrite] && ![writes finishWrite]);
    CHECK([ring copyFrom:sources[0] into:next gameQueue:game submitAndWait:onGame]);
    CHECK([ring copyFrom:nil into:next gameQueue:game submitAndWait:onGame]);
    __block unsigned attempts=0;
    CHECK(![ring copyFrom:resolved into:next gameQueue:game submitAndWait:^BOOL(id<MTL4CommandQueue> queue) {
        ++attempts;
        return queue==game;
    }]);
    CHECK(attempts==1);
    [game waitForEvent:gate value:8];
    [game signalEvent:gate value:9];
    id<MTLSharedEvent> copied=[device newSharedEvent];
    dispatch_semaphore_t started=dispatch_semaphore_create(0), entered=dispatch_semaphore_create(0);
    CHECK(copied && [ring copyFrom:resolved into:next gameQueue:game submitAndWait:^BOOL(id<MTL4CommandQueue> queue) {
        if (queue!=ring->g_pq4) return NO;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            dispatch_semaphore_signal(started);
            [writes beginWrite];
            dispatch_semaphore_signal(entered);
        });
        if (dispatch_semaphore_wait(started,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC))) return NO;
        if (!copyOn(queue,next->cb,next->allocator,residency,resolved,next->tex)) return NO;
        [queue signalEvent:copied value:1];
        return [copied waitUntilSignaledValue:1 timeoutMS:1000] &&
            dispatch_semaphore_wait(entered,DISPATCH_TIME_NOW)!=0;
    }]);
    CHECK(!dispatch_semaphore_wait(entered,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)));
    CHECK(gate.signaledValue==7 && ring.current==ready->tex && isFilled(next->tex,values[3]));
    [ring publishCompletedWithTemporalReset:NO];
    gate.signaledValue=8;
    CHECK([gate waitUntilSignaledValue:9 timeoutMS:5000]);
    CHECK([writes finishWrite] && [writes invalidate]);
    CHECK([ring copyFrom:resolved into:ready gameQueue:game submitAndWait:onGame]);
    // Three copies after ticket 5. Select 7, hold its GPU read back, then
    // write 9 without blocking. Only 10 reuses the selected slot.
    CHECK([ring nextPicture:YES]==7 && [ring nextPicture:NO]==8);
    CHECK([ring textureForPicture:7]==ready->tex && ring.current==next->tex);
    CHECK([ring pendingBeforeCurrentAfter:5]==ready->tex);
    CHECK([ring pendingBeforeCurrentAfter:6]==ready->tex);
    CHECK(![ring pendingBeforeCurrentAfter:0] && ![ring pendingBeforeCurrentAfter:7]);
    CHECK(![ring pendingBeforeCurrentAfter:8]);
    [alloc0 reset];
    [ring->g_pq4 waitForEvent:gate value:10];
    G3RingRead buffered=[ring readForSource:ready->tex];
    CHECK(buffered.ticket==7 && !buffered.detached && !buffered.enhanced);
    [ring beginRead:buffered];
    CHECK(copyOn(ring->g_pq4,read0,alloc0,residency,ready->tex,outputs[0]));
    [ring finishRead:buffered presenting:YES];
    CHECK(ready->rawRead==ring->read && next->rawRead<ring->read);
    CHECK([ring nextPicture:YES]==8);
    CHECK(![ring pendingBeforeCurrentAfter:6]);
    G3Picture *ninth=NULL,*tenth=NULL;
    CHECK(publish(ring,game,residency,sources[1],&ninth));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:9 timeoutMS:5000]);
    CHECK([ring nextPicture:YES]==8 && [ring nextPicture:NO]==9);
    CHECK(publish(ring,game,residency,sources[3],&tenth) && tenth==ready);
    CHECK(![ring->g_pring_ev waitUntilSignaledValue:10 timeoutMS:50]);
    gate.signaledValue=10;
    CHECK([ring->g_pring_ev waitUntilSignaledValue:10 timeoutMS:5000]);
    CHECK(isFilled(outputs[0],values[2]) && isFilled(tenth->tex,values[3]));
    CHECK([ring nextPicture:YES]==9);
    id<MTLTexture> previous=tenth->tex;
    CHECK([ring resize:nil device:device] && [ring current]==previous);
    CHECK(!first->view && !first->resident && !g3PictureBindings(first,sources[0],1.0f,NO,&error));
    CHECK([ring resize:desc device:device] && [ring current]==previous);
    CHECK([ring nextPicture:YES]==10 && [ring textureForPicture:10]==previous);
    CHECK([ring current]!=first->tex && isFilled([ring current],values[3]));
    CHECK(g3PictureBindings(first,sources[0],1.5f,NO,&error));
    CHECK(first->resident!=set && first->view==sources[0] && *(float *)first->exponent.contents==1.5f);
    // Enhanced snapshots participate in FIFO selection. Readback still
    // binds the raw texture of the newest picture, including across resize.
    G3Picture *eleven=[ring reserveWrite];
    g3PictureSetEnhanced(eleven,sources[1],YES);
    [ring publishCompletedWithTemporalReset:YES];
    CHECK(ring->publishedTemporalReset);
    double resetAt=ring->publishedAt;
    CHECK(![ring pendingBeforeCurrentAfter:9]);
    CHECK(ring.current==sources[1] && ring->publishedRaw==eleven->tex);
    G3Picture *twelve=[ring reserveWrite];
    g3PictureSetEnhanced(twelve,sources[2],NO);
    fill(twelve->tex,values[0]);
    [ring publishCompletedWithTemporalReset:NO];
    CHECK([ring textureForPicture:[ring nextPicture:YES]]==sources[1]);
    CHECK(ring.current==sources[2] && ring->publishedRaw==twelve->tex);
    CHECK(!ring->publishedTemporalReset);
    CHECK(ring->previousTemporalReset && ring->previousPublishedAt==resetAt);
    CHECK(![ring pendingBeforeCurrentAfter:10]); // Different spatial stages.
    id<MTLTexture> raw=twelve->tex;
    G3RingRead older=[ring readForSource:sources[1]];
    CHECK(older.ticket==11 && older.enhanced && older.spatialAfterTemporal && !older.detached);
    CHECK(![ring textureForPicture:10] && ![ring textureForPicture:13]);
    CHECK(![ring readForSource:previous].ticket && ![ring readForSource:eleven->tex].ticket);
    CHECK(![ring readForSource:nil].ticket);
    G3RingRead screenshot=[ring readForSource:raw], temporal=[ring readForSource:ring.current];
    CHECK(screenshot.ticket==12 && !screenshot.enhanced && !screenshot.spatialAfterTemporal);
    CHECK(temporal.ticket==12 && temporal.enhanced && !temporal.spatialAfterTemporal);
    for (unsigned i=0;i<3;i++) [residency addAllocation:ring->g_pring[i].tex];
    [residency commit];
    // Delay the screenshot and the enhanced display independently. A new
    // enhanced allocation must not discard the raw screenshot's dependency.
    [alloc0 reset]; [alloc1 reset];
    [ring->g_pq4 waitForEvent:gate value:11];
    [ring beginRead:screenshot];
    CHECK(copyOn(ring->g_pq4,read0,alloc0,residency,raw,outputs[0]));
    [ring finishRead:screenshot presenting:NO];
    CHECK(ring->admitted==10);
    [ring->g_pq4 waitForEvent:gate value:12];
    [ring beginRead:temporal];
    CHECK(copyOn(ring->g_pq4,read1,alloc1,residency,sources[2],outputs[1]));
    [ring finishRead:temporal presenting:YES];
    CHECK(ring->admitted==12 && ![ring readForSource:sources[1]].ticket);
    CHECK(twelve->rawRead+1==twelve->enhancedRead && twelve->enhancedRead==ring->read);
    G3Picture *slot=NULL;
    CHECK(publish(ring,game,residency,sources[1],&slot));
    CHECK(publish(ring,game,residency,sources[3],&slot));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:14 timeoutMS:5000]);
    g3PictureSetEnhanced(twelve,sources[2],YES);
    CHECK(twelve->enhancedRead==ring->read);
    g3PictureSetEnhanced(twelve,sources[1],YES);
    CHECK(!twelve->enhancedRead && twelve->rawRead==ring->read-1);
    CHECK(publish(ring,game,residency,sources[3],&slot) && slot==twelve);
    CHECK(![ring->g_pring_ev waitUntilSignaledValue:15 timeoutMS:50]);
    gate.signaledValue=11;
    CHECK([ring->g_pring_ev waitUntilSignaledValue:15 timeoutMS:5000]);
    CHECK(ring->g_pres_ev.signaledValue==ring->read-1);
    CHECK(isFilled(outputs[0],values[0]) && isFilled(raw,values[3]));
    gate.signaledValue=12;
    CHECK([ring->g_pres_ev waitUntilSignaledValue:ring->read timeoutMS:5000]);
    CHECK(isFilled(outputs[1],values[2]));

    // Hold a display read across close/reopen. The old image remains
    // displayable, but can't impose its waits on the new ring allocations.
    [alloc0 reset]; [alloc1 reset];
    [ring->g_pq4 waitForEvent:gate value:13];
    CHECK(readPicture(ring,read0,alloc0,residency,sources[1],outputs[0]));
    CHECK(slot->enhancedRead==ring->read);
    uint64_t held=ring->read;
    CHECK([ring resize:nil device:device]);
    CHECK(!slot->rawRead && !slot->enhancedRead && !slot->enhanced);
    CHECK(ring.current==sources[1] && ring->publishedRaw==raw);
    G3RingRead retained=[ring readForSource:ring.current];
    CHECK(retained.ticket==15 && retained.detached && retained.enhanced && retained.spatialAfterTemporal);
    desc.width=2*Side;
    CHECK([ring resize:desc device:device]);
    G3RingRead detached=[ring readForSource:raw];
    CHECK(detached.ticket==15 && detached.detached && !detached.enhanced);
    CHECK([ring readForSource:ring.current].spatialAfterTemporal);
    CHECK(![ring readForSource:slot->tex].ticket);
    [ring beginRead:detached];
    CHECK(copyOn(ring->g_pq4,read1,alloc1,residency,raw,outputs[1]));
    [ring finishRead:detached presenting:NO];
    CHECK(!slot->rawRead && !slot->enhancedRead && ring->read==held);
    [ring->g_pq4 signalEvent:gate value:14];

    id<MTLResidencySet> resized=[device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&error];
    id<MTLTexture> wide=[device newTextureWithDescriptor:desc];
    CHECK(resized && wide);
    uint8_t pattern[2*PixelBytes], actual[2*PixelBytes];
    for (unsigned i=0;i<sizeof(pattern);i++) pattern[i]=(uint8_t)(i*17+13);
    MTLRegion region=MTLRegionMake2D(0,0,2*Side,Side);
    [wide replaceRegion:region mipmapLevel:0 withBytes:pattern bytesPerRow:8*Side];
    [resized addAllocation:wide];
    for (unsigned i=0;i<3;i++) [resized addAllocation:ring->g_pring[i].tex];
    [resized commit];
    for (unsigned i=0;i<3;i++) CHECK(publish(ring,game,resized,wide,&slot));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:18 timeoutMS:5000]);
    CHECK(gate.signaledValue==12 && slot==twelve && slot->tex==ring.current);
    CHECK(![ring readForSource:raw].ticket && ![ring readForSource:sources[1]].ticket);
    CHECK(![ring readForSource:ring.current].spatialAfterTemporal);
    [slot->tex getBytes:actual bytesPerRow:8*Side fromRegion:region mipmapLevel:0];
    CHECK(!memcmp(pattern,actual,sizeof(pattern)));
    gate.signaledValue=13;
    CHECK([gate waitUntilSignaledValue:14 timeoutMS:5000]);
    CHECK(isFilled(outputs[0],values[1]) && isFilled(outputs[1],values[3]));
    // Exercise the opposite decision too. The previous enhanced allocation
    // is reused on the next rotation, so a real GPU write must wait.
    id<MTLTexture> enhanced=[device newTextureWithDescriptor:desc];
    id<MTLTexture> displayedWide=[device newTextureWithDescriptor:desc];
    CHECK(enhanced && displayedWide);
    [enhanced replaceRegion:region mipmapLevel:0 withBytes:pattern bytesPerRow:8*Side];
    [resized addAllocation:enhanced]; [resized addAllocation:displayedWide]; [resized commit];
    memset(actual,0x42,sizeof(actual));
    [wide replaceRegion:region mipmapLevel:0 withBytes:actual bytesPerRow:8*Side];
    G3Picture *nineteen=[ring reserveWrite];
    CHECK(nineteen);
    g3PictureSetEnhanced(nineteen,enhanced,YES);
    CHECK(publish(ring,game,resized,wide,&slot) && slot==nineteen);
    CHECK([ring->g_pring_ev waitUntilSignaledValue:19 timeoutMS:5000]);
    [alloc0 reset];
    [ring->g_pq4 waitForEvent:gate value:15];
    CHECK(readPicture(ring,read0,alloc0,resized,enhanced,displayedWide));
    CHECK(publish(ring,game,resized,wide,&slot));
    CHECK(publish(ring,game,resized,wide,&slot));
    CHECK([ring->g_pring_ev waitUntilSignaledValue:21 timeoutMS:5000]);
    CHECK([ring reserveWrite]==nineteen);
    g3PictureSetEnhanced(nineteen,enhanced,NO);
    CHECK(nineteen->enhancedRead==ring->read && !nineteen->rawRead);
    [ring waitForReaders:nineteen on:game];
    CHECK(copyOn(game,nineteen->cb,nineteen->allocator,resized,wide,enhanced));
    [game signalEvent:gate value:16];
    CHECK(![gate waitUntilSignaledValue:16 timeoutMS:50]);
    gate.signaledValue=15;
    CHECK([gate waitUntilSignaledValue:16 timeoutMS:5000]);
    [displayedWide getBytes:actual bytesPerRow:8*Side fromRegion:region mipmapLevel:0];
    CHECK(!memcmp(pattern,actual,sizeof(pattern)));
    [enhanced getBytes:actual bytesPerRow:8*Side fromRegion:region mipmapLevel:0];
    for (unsigned i=0;i<sizeof(actual);i++) CHECK(actual[i]==0x42);
    uint64_t last=ring->picture;
    G3Picture *left=[ring reserveWrite];
    g3PictureSetEnhanced(left,sources[0],NO);
    [ring publishCompletedWithTemporalReset:YES];
    double leftTime=ring->publishedAt;
    G3Picture *right=[ring reserveWrite];
    g3PictureSetEnhanced(right,sources[1],NO);
    [ring publishCompletedWithTemporalReset:NO];
    CHECK(ring->previousPublishedAt==leftTime && ring->previousTemporalReset && !ring->publishedTemporalReset);
    CHECK([ring pendingBeforeCurrentAfter:last]==sources[0] && ring.current==sources[1]);
    CHECK([ring readForSource:sources[0]].ticket==last+1);
    CHECK([ring readForSource:sources[1]].ticket==last+2);
    CHECK([ring resize:nil device:device] && ![ring pendingBeforeCurrentAfter:last]);
    puts("PASS: ordered capture metadata, incompatible stages and detached slots");
    puts("PASS: independent temporal and raw reads, retained hybrid display and resize under GPU load");
#undef CHECK
    puts("PASS: Metal 4 presentation ring gated reuse, ordered live overwrite, mobile rejection and resume");
    return YES;
}

int main(int argc,char **argv) {
    (void)argc;
    (void)argv;
    @autoreleasepool {
        unsetenv("G3_BENCH_NO_AUTO_CAPTURE");
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        if (!device || ![device supportsFamily:MTLGPUFamilyMetal4]) {
            fprintf(stderr,"A Metal 4 device is required\n");
            return 77;
        }
        printf("Metal 4 device: %s\n",device.name.UTF8String);
        return resourceFailures(device) && exercise(device) ? 0 : 1;
    }
}

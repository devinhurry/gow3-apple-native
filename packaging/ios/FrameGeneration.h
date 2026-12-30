// SPDX-License-Identifier: MIT
// nxnative nvn_fg.inc, adapted to G3PresentRing and the Play lifecycle.
// Main owns the display links. Capture admission is serialized by the ring
// monitor. Only the serial worker owns job, phase and presentation state.
#pragma once
#import <MetalFX/MetalFX.h>
#import "FrameFlow.h"
#import "FrameSchedule.h"
#import "MetalSubmit.h"
#import "PresentRing.h"
#import <QuartzCore/QuartzCore.h>
#include <stdatomic.h>

static NSUInteger fg_limit(NSUInteger w, NSUInteger h) { return MIN(w, h) >= 1080 ? 1080 : 720; }
static void fg_extent(NSUInteger w, NSUInteger h, NSUInteger *ow, NSUInteger *oh) {
    if (!w || !h) { *ow = *oh = 0; return; }
    double edge = fg_limit(w, h);
    double scale = fmin(1., fmin(edge / fmin(w, h), sqrt(edge * edge * 16. / 9. / ((double)w * h))));
    *ow = MAX(2u, (NSUInteger)(w * scale) & ~(NSUInteger)1);
    *oh = MAX(2u, (NSUInteger)(h * scale) & ~(NSUInteger)1);
}

#include "FrameSlots.h"

@interface G3FGPool : NSObject {
@public
    G3FGAvailability available;
    dispatch_block_t wake;
}
@end
@implementation G3FGPool
@end

@interface G3FGSlot : NSObject {
@public
    G3FGPool *pool;
    unsigned index;
    id<MTLTexture> original, generated;
    id<MTL4CommandAllocator> allocator;
    id<MTL4CommandBuffer> buffer;
}
@end
@implementation G3FGSlot
@end

// Capture, flow and both presentation feedback blocks retain the job.
// An original can be displayed while flow is still in flight.
@interface G3FGJob : NSObject {
@public
    G3FGSlot *slot;
    uint64_t ticket, previous, history;
    double time, interval, originalAt;
    BOOL interpolate, processing, generated, temporalReset;
}
@end
@implementation G3FGJob
- (void)dealloc {
    if (slot && g3ReturnFGSlot(&slot->pool->available,slot->index)) slot->pool->wake();
}
@end

@class G3FrameGeneration;
@interface G3FGPresent : NSObject
@property(nonatomic,strong) G3FrameGeneration *owner;
@property(nonatomic) double deadline, at;
// The endpoint and history tickets survive until drawable feedback. Zero previous
// means an original. Capture-only submissions do not present a drawable.
@property(nonatomic) uint64_t picture, previous, history;
@property(nonatomic,copy) void (^shown)(double);
@property(nonatomic,copy) void (^completed)(NSError *);
@property(nonatomic,strong) id<MTL4CommandQueue> queue;
@end
@implementation G3FGPresent
@end

typedef BOOL (^G3FGSubmit)(id<MTLTexture>,id<MTLTexture>,id<CAMetalDrawable>,G3FGPresent *);
@interface G3FrameGeneration : NSObject<CAMetalDisplayLinkDelegate> {
@public
    CAMetalLayer *layer;
    uint64_t generation;
    int screenRate;
    unsigned sourceRate;
    BOOL spatial,temporal,traceFlow;
    G3RGMode graphMode;
    id<MTL4FXSpatialScaler> scaler;
    NSUInteger width, height;
#if TARGET_OS_OSX
    NSScreen *screen;
#endif
    G3FGSubmit submit;
    void (^resumeInputs)(G3FrameGeneration *);
    void (^flowCompleted)(id<MTL4CommitFeedback>);
    void (^failure)(NSString *);
}
- (BOOL)start:(id<MTL4Compiler>)compiler library:(id<MTLLibrary>)library
        source:(unsigned)source target:(int)target error:(NSError **)error;
- (BOOL)capture:(G3PresentRing *)ring after:(uint64_t)last interpolate:(BOOL)interpolate;
- (BOOL)capturePublication:(G3PresentRing *)ring interpolate:(BOOL)interpolate retry:(BOOL)retry;
- (BOOL)usesPublicationClock;
- (BOOL)activeGeneration;
- (void)fail:(NSString *)message;
- (BOOL)stopped;
- (void)stop;
- (void)stopWithCompletion:(dispatch_block_t)completion;
@end

@implementation G3FrameGeneration {
    dispatch_queue_t _worker;
    id<MTL4CommandQueue> _flowQueue, _presentQueue;
    FgFlow *_flow;
    G3FGSlot *_slots[G3FGSlots];
    G3FGPool *_pool;
    G3FGPending _pending; // ring monitor
#if defined(G3_HOST_EOP_PROBE)
    G3FGJob *_testHeld[G3FGSlots];
    unsigned _testStart, _testCount;
#endif
    NSMutableArray<G3FGJob *> *_jobs;
    CAMetalDisplayLink *_metal;
    CADisplayLink *_clock;
    _Atomic bool _stopped, _updatePending;
    _Atomic uint64_t _update, _refreshNS;
    int _rate, _hz, _inFlight;
    BOOL _useLink, _onscreen, _matchRefresh;
    G3FGLinkClock _linkClock;
    double _interval, _previousTime, _firstOriginal, _lastOriginal, _refreshAt;
    uint64_t _previous, _lastTicket, _seed, _refreshTicket, _skipped;
    id<CAMetalDrawable> _held;
    uint64_t _heldUpdate;
    double _heldTarget, _heldDeadline;
    _Atomic double _lastUpdate; // main display link, read on the capture thread
    double _lastCapture; // ring monitor
    unsigned _generated, _originals, _late, _shown, _generatedShown;
}

- (BOOL)stopped { return atomic_load(&_stopped); }
- (BOOL)usesPublicationClock { return (!_useLink || _matchRefresh) && g3RGExecuting(graphMode); }
- (void)stop { [self stopWithCompletion:nil]; }
- (void)stopWithCompletion:(dispatch_block_t)completion {
    atomic_store(&_stopped,true);
    [_metal invalidate]; _metal=nil;
    [_clock invalidate]; _clock=nil;
    if (_worker) dispatch_async(_worker, ^{
        self->_held=nil;
        [self->_jobs removeAllObjects];
        if (completion) dispatch_async(dispatch_get_main_queue(),completion);
    });
}

- (BOOL)activeGeneration {
#if TARGET_OS_IOS
    G3MobileState state=g3_mobile_state();
    return state.active && state.generation==generation;
#else
    return YES;
#endif
}

- (void)fail:(NSString *)message {
    if (self.activeGeneration && !atomic_exchange(&_stopped,true)) failure(message);
}

- (void)tick:(CADisplayLink *)link {
    double dt=link.targetTimestamp-link.timestamp;
    if (isfinite(dt) && dt>0 && dt<.1) atomic_store(&_refreshNS,llround(dt*1e9));
}

- (BOOL)start:(id<MTL4Compiler>)compiler library:(id<MTLLibrary>)library
        source:(unsigned)source target:(int)target error:(NSError **)error {
    id<MTLDevice> device=layer.device;
    _worker=dispatch_queue_create("g3.framegen",dispatch_queue_attr_make_with_qos_class(
                                  DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE,0));
    _flowQueue=[device newMTL4CommandQueue];
    _presentQueue=[device newMTL4CommandQueue];
    if (!_flowQueue || !_presentQueue || !library) return NO;
    _flow=fg_flow_new(device,compiler,library,width,height,graphMode,error);
    if (!_flow) return NO;
    _jobs=[NSMutableArray arrayWithCapacity:G3FGSlots];
    _pool=[G3FGPool new];
    atomic_init(&_pool->available.state,G3FGFree);
    __weak G3FrameGeneration *weak=self;
    _pool->wake=^{
        G3FrameGeneration *owner=weak;
        if (owner) dispatch_async(owner->_worker, ^{
            if (!owner.stopped) owner->resumeInputs(owner);
        });
    };
#if defined(G3_HOST_EOP_PROBE)
    const char *hold=getenv("G3_TEST_SLOT_PRESSURE");
    if (hold) {
        char extra;
        if (sscanf(hold,"%u,%u%c",&_testStart,&_testCount,&extra)!=2 ||
            _testStart<=G3FGSlots || !_testCount || _testCount>3 || !traceFlow) return NO;
    }
#endif
    for (unsigned i=0;i<G3FGSlots;i++) {
        G3FGSlot *s=_slots[i]=[G3FGSlot new];
        s->pool=_pool;
        s->index=i;
        MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                width:width height:height mipmapped:NO];
        desc.storageMode=MTLStorageModePrivate;
        desc.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        s->original=[device newTextureWithDescriptor:desc];
        s->generated=fg_flow_tex(device,MTLPixelFormatBGRA8Unorm,width,height);
        s->allocator=[device newCommandAllocator];
        s->buffer=[device newCommandBuffer];
        if (!s->original || !s->generated || !s->allocator || !s->buffer) return NO;
        [_flow->resident addAllocation:s->original];
        [_flow->resident addAllocation:s->generated];
    }
    [_flow->resident commit];
    sourceRate=source;
    _interval=1./source;
    _rate=target;
    _useLink=source>=60;
    _matchRefresh=_useLink && source==target && g3RGExecuting(graphMode);
    _hz=target;
    if (target==48 || target==80) {
        BOOL exact=screenRate==target;
#if TARGET_OS_IOS
        exact|=screenRate>=120 && UIDevice.currentDevice.userInterfaceIdiom==UIUserInterfaceIdiomPhone;
#endif
        if (!exact) _hz=screenRate;
    }
    if (_useLink) {
        _metal=[[CAMetalDisplayLink alloc] initWithMetalLayer:layer];
        if (!_metal) return NO;
        _metal.delegate=self;
        _lastUpdate=CACurrentMediaTime();
        _metal.preferredFrameLatency=1;
        _metal.preferredFrameRateRange=CAFrameRateRangeMake(_hz,_hz,_hz);
        [_metal addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    } else {
#if TARGET_OS_IOS
        _clock=[CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
#else
        _clock=[screen displayLinkWithTarget:self selector:@selector(tick:)];
#endif
        if (!_clock) return NO;
        _clock.preferredFrameRateRange=CAFrameRateRangeMake(_hz,_hz,_hz);
        [_clock addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
    g3RenderLog("framegen source=%u target=%d hz=%d mode=%s flow=%lux%lu",source,target,_hz,
                _useLink ? "display" : "pairs",(unsigned long)width,(unsigned long)height);
    return YES;
}

// Check the drawable clock once per input, never on a delayed slot wake.
- (BOOL)linkAliveAt:(double)time {
    if (!_useLink) return YES;
    double now=CACurrentMediaTime();
    if (time-_lastCapture>1.) _lastUpdate=now;
    _lastCapture=time;
    if (now-_lastUpdate<=1.) return YES;
    [self fail:@"Metal display link stopped supplying drawables"];
    return NO;
}

// The caller holds the ring monitor. Only the short snapshot reads the
// published slot. Do not put the flow search or drawable waits on g_pq4.
- (BOOL)snapshot:(G3PresentRing *)ring source:(id<MTLTexture>)source picture:(uint64_t)picture
            time:(double)time reset:(BOOL)reset interpolate:(BOOL)interpolate {
    if (atomic_load(&_stopped) || ![self linkAliveAt:time]) return YES;
    int index=g3TakeFGSlot(&_pool->available,false);
    if (index<0) {
        // Bounded shedding. Distinguish occupied slots from a publication
        // the display thread never saw. The ticket gap invalidates history.
        if (traceFlow) g3RenderLog("[graph-busy] %llu",picture);
        return YES;
    }
    return [self submitSnapshot:ring source:source slot:_slots[index]
                          input:(G3FGInput){picture,time,reset,interpolate}];
}

- (BOOL)submitSnapshot:(G3PresentRing *)ring source:(id<MTLTexture>)source
                  slot:(G3FGSlot *)s input:(G3FGInput)input {
    G3FGJob *job=[G3FGJob new];
    job->slot=s; job->ticket=input.ticket; job->time=input.time; job->interval=_interval;
    job->interpolate=input.interpolate;
    // Capture the boundary with its image. The worker may run after the
    // next publication, even when the MetalFX output size stays constant.
    job->temporalReset=input.reset;
#if defined(G3_HOST_EOP_PROBE)
    if (_testStart && input.ticket<_testStart && input.ticket+G3FGSlots>=_testStart)
        _testHeld[s->index]=job;
#endif
    G3FGPresent *plan=[G3FGPresent new];
    plan.owner=self;
    plan.queue=ring->g_pq4;
    plan.deadline=INFINITY;
    plan.completed=^(NSError *error) {
        dispatch_async(self->_worker, ^{
            if (atomic_load(&self->_stopped)) return;
            if (error) [self fail:error.description];
            else [self captured:job];
        });
    };
    return submit(source,s->original,nil,plan);
}

- (BOOL)capture:(G3PresentRing *)ring after:(uint64_t)last interpolate:(BOOL)interpolate {
    uint64_t picture=ring->picture;
    if (!picture || !ring.current) return NO;
    if (g3RGExecuting(graphMode) && last && picture-1>last) {
        id<MTLTexture> older=[ring pendingBeforeCurrentAfter:last];
        // Only the admission thread acquires slots. The worker can release them but cannot
        // take the one reserved here for the newest publication.
        unsigned available=__builtin_popcount(atomic_load(&_pool->available.state)&G3FGFree);
        if (older && available>=2) {
            if (![self snapshot:ring source:older picture:picture-1 time:ring->previousPublishedAt
                           reset:ring->previousTemporalReset interpolate:interpolate]) return NO;
            if (traceFlow) g3RenderLog("[graph-recover] %llu %llu %llu %u %.9f %.9f",last,picture-1,
                picture,ring->previousTemporalReset,ring->previousPublishedAt,ring->publishedAt);
        } else if (traceFlow) {
            g3RenderLog("[graph-gap] %llu %llu %u %u",last,picture,older!=nil,available);
        }
    }
    return [self snapshot:ring source:ring.current picture:picture time:ring->publishedAt
                    reset:ring->publishedTemporalReset interpolate:interpolate];
}

// The ring monitor protects both enqueue and retry. A late wake may race
// a new publication, but only VideoOut observes cadence and enqueues it.
- (BOOL)capturePublication:(G3PresentRing *)ring interpolate:(BOOL)interpolate retry:(BOOL)retry {
    uint64_t current=ring->picture;
    if (retry) {
        if (!_pending.count || _pending.items[_pending.count-1].ticket!=current) return YES;
    } else {
        if (![self linkAliveAt:ring->publishedAt]) return NO;
        while (_pending.count && _pending.items[0].ticket<current-1) {
            if (traceFlow) g3RenderLog("[graph-busy] %llu",_pending.items[0].ticket);
            g3PopFGInput(&_pending);
        }
        if (_pending.count>=2 || (_pending.count && _pending.items[0].ticket>=current)) return NO;
        _pending.items[_pending.count++]=(G3FGInput){current,ring->publishedAt,ring->publishedTemporalReset,interpolate};
    }
    while (_pending.count) {
        G3FGInput input=_pending.items[0];
        BOOL older=input.ticket!=current;
        id<MTLTexture> source=older ? [ring pendingBeforeCurrentAfter:ring->admitted] : ring.current;
        if (!source || input.ticket<=ring->admitted ||
            input.time!=(older ? ring->previousPublishedAt : ring->publishedAt) ||
            input.reset!=(older ? ring->previousTemporalReset : ring->publishedTemporalReset)) {
            // A resize can detach the old picture. Do not sample its replacement.
            if (!older) return NO;
            if (traceFlow) g3RenderLog("[graph-busy] %llu",input.ticket);
            g3PopFGInput(&_pending);
            continue;
        }
        int index=g3TakeFGSlot(&_pool->available,true);
        if (index<0) {
            if (!retry && traceFlow) g3RenderLog("[graph-pending] %llu %u %.9f",current,
                _pending.count,ring->publishedAt);
#if defined(G3_HOST_EOP_PROBE)
            if (!retry && _testStart && current==_testStart+_testCount-1) {
                for (unsigned i=0;i<G3FGSlots;i++) if (!_testHeld[i]) return NO;
                g3RenderLog("[graph-release-slots] %llu %u %u",current,_testCount,G3FGSlots);
                for (unsigned i=0;i<G3FGSlots;i++) _testHeld[i]=nil;
            }
#endif
            return YES;
        }
        double start=traceFlow ? CACurrentMediaTime() : 0;
        if (![self submitSnapshot:ring source:source slot:_slots[index] input:input] ||
            ring->admitted!=input.ticket) return NO;
        if (traceFlow) {
            g3RenderLog("[graph-input] %llu %u %.9f %.9f %.9f",input.ticket,(unsigned)input.reset,
                        input.time,start,CACurrentMediaTime());
            if (older || retry) g3RenderLog("[graph-resume] %llu %llu %u",input.ticket,current,(unsigned)retry);
        }
        g3PopFGInput(&_pending);
    }
    return YES;
}

- (void)captured:(G3FGJob *)job {
    [_jobs addObject:job];
    if (!job->interpolate) {
        if (traceFlow && _matchRefresh) g3RenderLog("[graph-link-original] %llu %.9f",job->ticket,job->time);
        _previous=0;
        [self ready];
        return;
    }
    BOOL reset=job->temporalReset || !_previous || job->ticket!=_previous+1 || !(job->time>_previousTime) ||
               job->time-_previousTime>1./15;
    BOOL generate=!reset && _onscreen;
    if (_matchRefresh) {
        BOOL held=_held && CACurrentMediaTime()<_heldDeadline && _heldUpdate==atomic_load(&_update);
        G3FGLinkPlan timing=g3FGLinkPlan(_linkClock,1./_hz,job->time,_previousTime,_lastOriginal,held);
        job->originalAt=timing.original;
        generate=generate && timing.midpoint;
        if (traceFlow) g3RenderLog("[graph-link] %llu %.9f %.9f %.9f %.9f %.9f %u %u",job->ticket,
            job->time,_linkClock.target,_linkClock.lead,_lastOriginal,job->originalAt,(unsigned)held,(unsigned)generate);
    }
    G3FGSlot *s=job->slot;
    [s->allocator reset];
    id<MTL4CommandBuffer> cb=s->buffer;
    [cb beginCommandBufferWithAllocator:s->allocator];
    int result=fg_flow_encode(cb,_flow,s->original,generate ? s->generated : nil,
                              job->ticket,_previous,reset);
    [cb endCommandBuffer];
    if (result<0) { [self fail:@"flow encoding failed"]; return; }
    if (result>0) {
        job->previous=_previous;
        job->history=_flow->lastPlan.historyFrame;
    }
    if (traceFlow) g3RenderLog("[graph-flow] %llu %llu %llu %u",job->ticket,job->previous,job->history,(unsigned)reset);
    _previous=job->ticket; _previousTime=job->time;
    job->processing=YES;
    job->generated=result>0;
    MTL4CommitOptions *options=[MTL4CommitOptions new];
    [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
        NSError *error=feedback.error;
        if (!error && result>0 && self->flowCompleted)
            self->flowCompleted(feedback);
        dispatch_async(self->_worker, ^{
            job->processing=NO;
            if (error) [self fail:error.description];
            else [self ready];
        });
    }];
    if (!g3CommitMetal4(_flowQueue,&cb,1,options,NO,NULL,nil,nil)) [self fail:@"flow submission failed"];
}

- (void)confirmed:(uint64_t)ticket time:(double)time ideal:(double)ideal {
    if (atomic_load(&_stopped)) return;
    if (!isfinite(time) || time<=0) {
        if (ticket) _skipped=ticket;
        return;
    }
    _shown++;
    if (!ticket) {
        if (!(_generatedShown++)) g3RenderLog("framegen first generated image confirmed");
        return;
    }
    _onscreen=YES;
    if (!_useLink && ticket>_refreshTicket && time>=_refreshAt) {
        // Correct the seed once. Snapping each 24 FPS original accumulates ceil bias.
        if (_seed && ticket>=_seed && ideal>0) {
            if (_lastOriginal>0) _lastOriginal+=time-ideal;
            _seed=0;
        }
        _refreshAt=time; _refreshTicket=ticket;
    }
}

// A negative result keeps the original queued for a later display update.
- (int)present:(G3FGJob *)job original:(BOOL)original drawable:(id<CAMetalDrawable>)drawable
            at:(double)at deadline:(double)deadline {
    if (!_useLink) drawable=[layer nextDrawable];
    if (atomic_load(&_stopped) || drawable.layer!=layer) return 0;
    if (CACurrentMediaTime()>=deadline) return -1;
    uint64_t ticket=original ? job->ticket : 0;
    double ideal=job->originalAt;
    G3FGPresent *p=[G3FGPresent new];
    p.owner=self;
    p.queue=_presentQueue;
    if (!original && (!job->previous || job->previous!=_lastTicket || job->ticket!=job->previous+1 ||
                      !job->history || (job->history!=job->previous && job->history!=job->previous-1))) {
        [self fail:@"interpolation input changed before presentation"];
        return 0;
    }
    p.picture=job->ticket;
    p.previous=original ? 0 : job->previous;
    p.history=original ? 0 : job->history;
    p.at=at; p.deadline=deadline;
    __weak G3FrameGeneration *weak=self;
    p.shown=^(double time) {
        G3FrameGeneration *owner=weak;
        if (owner) dispatch_async(owner->_worker, ^{ [owner confirmed:ticket time:time ideal:ideal]; });
    };
    p.completed=^(NSError *error) {
        (void)job; // Retain both slot textures until the GPU has finished reading.
        dispatch_async(self->_worker, ^{
            self->_inFlight--;
            if (error) [self fail:error.description];
            else [self ready];
        });
    };
    if (!submit(original ? job->slot->original : job->slot->generated,drawable.texture,drawable,p)) return -1;
    ++_inFlight;
    if (original) {
        if (++_originals%120==0)
            g3RenderLog("framegen original_submits=%u generated_submits=%u generated_shown=%u total_shown=%u late=%u",
                        _originals,_generated,_generatedShown,_shown,_late);
    } else ++_generated;
    return 1;
}

- (void)pumpPairs {
    while (_jobs.count && _inFlight<G3FGSlots && !atomic_load(&_stopped)) { @autoreleasepool {
        G3FGJob *job=_jobs.firstObject;
        if (job->processing) return;
        double refresh=atomic_load(&_refreshNS)*1e-9;
        if (!refresh) refresh=1./screenRate;
        if (!job->originalAt) {
            double next=_lastOriginal+job->interval;
            double now=CACurrentMediaTime();
            BOOL continuous=_lastOriginal>0 && job->ticket==_lastTicket+1;
            BOOL expired=continuous && job->temporalReset && g3PairSeedExpired(next,_rate,_refreshAt,refresh,now);
            if (expired) {
                continuous=NO;
                if (traceFlow) g3RenderLog("[graph-reseed] %llu",job->ticket);
            }
            if (continuous) job->originalAt=next;
            else {
                job->originalAt=expired && g3RGExecuting(graphMode) ?
                    g3PairRestart(now,job->interval,_rate,_refreshAt,refresh) : now+job->interval;
                _seed=job->ticket;
            }
            if (traceFlow && expired)
                g3RenderLog("[graph-restart] %llu %.9f",job->ticket,
                            g3PairTime(now+job->interval,_rate,_refreshAt,refresh));
            if (traceFlow && job->temporalReset)
                g3RenderLog("[graph-phase] %llu %.9f %.9f %.9f %.9f %.9f",job->ticket,now,
                    g3PairTime(next,_rate,_refreshAt,refresh),g3PairTime(job->originalAt,_rate,_refreshAt,refresh),
                    refresh,job->interval);
        }
        double original=g3PairTime(job->originalAt,_rate,_refreshAt,refresh);
        if (job->generated) {
            job->generated=NO;
            double mid=g3PairTime(job->originalAt-job->interval/2,_rate,_refreshAt,refresh);
            @autoreleasepool {
                if (![self canPair:job->ticket] || mid>=original || CACurrentMediaTime()>=original || _inFlight>=G3FGSlots-1 ||
                    [self present:job original:NO drawable:nil at:mid deadline:original]<=0) ++_late;
            }
        }
        int sent=[self present:job original:YES drawable:nil at:original deadline:INFINITY];
        if (sent<0) return;
        [_jobs removeObjectAtIndex:0];
        if (sent) {
            _lastOriginal=CACurrentMediaTime()<job->originalAt ? job->originalAt : 0;
            _lastTicket=job->ticket;
        }
    }}
}

- (BOOL)canPair:(uint64_t)ticket {
    return _lastTicket && ticket==_lastTicket+1 && _skipped!=_lastTicket;
}
- (void)ready {
    if (atomic_load(&_stopped)) return;
    if (!_useLink) { [self pumpPairs]; return; }
    if (!_held) return;
    if (CACurrentMediaTime()>=_heldDeadline || _heldUpdate!=atomic_load(&_update)) {
        _held=nil; return;
    }
    G3FGJob *job=_jobs.firstObject;
    if (!job || !job->generated || job->processing || ![self canPair:job->ticket] || _inFlight>=G3FGSlots-1) return;
    double original=_matchRefresh ? job->originalAt : _lastOriginal+job->interval;
    double mid=_matchRefresh ? original-1./_hz : _lastOriginal+job->interval/2;
    if (fg_frame_for_update(_heldTarget,1./_hz,original,mid,1,1)!=FG_TICK_GENERATED) return;
    job->generated=NO;
    if ([self present:job original:NO drawable:_held at:0 deadline:_heldDeadline]<=0) ++_late;
    _held=nil;
}
- (void)display:(id<CAMetalDrawable>)drawable target:(double)target deadline:(double)deadline update:(uint64_t)update {
    _held=nil;
    if (atomic_load(&_stopped) || !drawable || !isfinite(target) || !(CACurrentMediaTime()<deadline)) return;
    G3FGJob *job=_jobs.firstObject;
    double original=target,mid=INFINITY,refresh=1./_hz;
    if (_matchRefresh) {
        if (!job) {
            // A capture may finish on the worker before this update expires.
            original=target+refresh;
            mid=target;
        } else if (job->originalAt>0) {
            original=job->originalAt;
            mid=original-refresh;
        }
    } else if (!job || (job->interpolate && !(_lastOriginal && CACurrentMediaTime()-job->time>=job->interval))) {
        if (!_lastOriginal) {
            if (!job) return;
            if (!_firstOriginal) _firstOriginal=target+_interval/2;
            original=_firstOriginal;
        } else {
            original=_lastOriginal+_interval;
            mid=_lastOriginal+_interval/2;
        }
    }
    BOOL pair=[self canPair:job ? job->ticket : _lastTicket+1] && (!job || job->generated);
    int frame=fg_frame_for_update(target,refresh,original,mid,1,pair);
    if (frame==FG_TICK_ORIGINAL && job && _inFlight<G3FGSlots) {
        if (job->generated) ++_late;
        job->generated=NO;
        int sent=[self present:job original:YES drawable:drawable at:0 deadline:deadline];
        if (sent<0) return;
        [_jobs removeObjectAtIndex:0];
        if (sent) {
            _lastOriginal=fabs(target-original)<=refresh/2+1e-9 ? original : target;
            _lastTicket=job->ticket;
        }
    } else if (frame==FG_TICK_GENERATED && update==atomic_load(&_update)) {
        _held=drawable; _heldTarget=target; _heldDeadline=deadline; _heldUpdate=update;
        double delay=fmax(0,deadline-CACurrentMediaTime());
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(delay*NSEC_PER_SEC)),_worker,^{
            if (self->_heldUpdate==update) self->_held=nil;
        });
        [self ready];
    }
}

- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)update {
    double target=update.targetPresentationTimestamp, deadline=update.targetTimestamp;
    double received=CACurrentMediaTime();
    if (link!=_metal || !(received<deadline)) return;
    if (update.drawable) _lastUpdate=CACurrentMediaTime();
    uint64_t number=atomic_fetch_add(&_update,1)+1;
    if (atomic_exchange(&_updatePending,true)) return;
    id<CAMetalDrawable> drawable=update.drawable;
    dispatch_async(_worker, ^{
        if (self->_matchRefresh) g3FGLinkObserve(&self->_linkClock,target,received,1./self->_hz);
        [self display:drawable target:target deadline:deadline update:number];
        atomic_store(&self->_updatePending,false);
    });
}
@end

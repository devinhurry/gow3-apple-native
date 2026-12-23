// SPDX-License-Identifier: GPL-2.0-or-later
// Completion protocol adapted from nxnative (seedds, MIT, third_party/nxnative/LICENSE).
#import "Timeline.h"
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

enum { PostCount=16 };
typedef struct {
    uint64_t fence;
    BOOL ready;
    NSArray<dispatch_block_t> *__strong actions;
} G3Post;

@implementation G3Timeline {
    pthread_mutex_t _lock;
    pthread_cond_t _progress;
    G3Post _post[PostCount];
    uint64_t _issued;
    _Atomic uint64_t _done;
    NSError *_error;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device {
    if ((self=[super init])) {
        pthread_mutex_init(&_lock,NULL);
        pthread_cond_init(&_progress,NULL);
        _signal=[device newSharedEvent];
        if (!_signal) return nil;
    }
    return self;
}
- (void)dealloc {
    pthread_cond_destroy(&_progress);
    pthread_mutex_destroy(&_lock);
}
- (uint64_t)done { return atomic_load_explicit(&_done,memory_order_acquire); }
- (BOOL)registerFence:(uint64_t)fence actions:(NSArray<dispatch_block_t> *)actions {
    pthread_mutex_lock(&_lock);
    G3Post *r=&_post[fence%PostCount];
    BOOL ok=!_error && !r->fence && fence==_issued+1;
    if (ok) {
        r->actions=[actions copy];
        r->ready=NO;
        r->fence=_issued=fence;
    }
    pthread_mutex_unlock(&_lock);
    return ok;
}
// The claim stays locked through the last write. A waiter can never observe
// a published fence while the feedback handler still owns pending writes.
// Completion actions may write guest memory or raise a kernel event. They
// must never wait for this queue, acquire a slot, or call back into replay.
- (void)complete:(uint64_t)fence prefix:(BOOL)prefix error:(NSError *)error {
    pthread_mutex_lock(&_lock);
    if (error && !_error) _error=error;
    if (!_error && fence>_done && fence<=_issued) {
        G3Post *r=&_post[fence%PostCount];
        if (r->fence==fence) r->ready=YES;
        while (_done<_issued) {
            uint64_t next=_done+1;
            G3Post *head=&_post[next%PostCount];
            if (head->fence!=next || (!head->ready && !(prefix && next<=fence))) break;
            @autoreleasepool {
                for (dispatch_block_t action in head->actions) action();
                head->actions=nil;
            }
            head->fence=0;
            atomic_store_explicit(&_done,next,memory_order_release);
        }
    }
    pthread_cond_broadcast(&_progress);
    pthread_mutex_unlock(&_lock);
}
- (void)feedback:(uint64_t)fence error:(NSError *)error {
    [self complete:fence prefix:NO error:error];
}
- (BOOL)early:(uint64_t)fence {
    if (self.done>=fence) return YES;
    if (_signal.signaledValue<fence) return NO;
    [self complete:fence prefix:YES error:nil];
    return self.done>=fence;
}
- (BOOL)wait:(uint64_t)fence timeoutMS:(uint64_t)ms error:(NSError **)error {
    if (self.done>=fence) return YES;
    uint64_t deadline=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)+ms*1000000;
    // Only the real queue signals this event. A callback never advances it
    // on the CPU. A timeout and a failed commit cannot authorize an early run.
    if (_signal.signaledValue>=fence ||
        (ms && [_signal waitUntilSignaledValue:fence timeoutMS:MIN(ms,2ull)]))
        if ([self early:fence]) return YES;
    pthread_mutex_lock(&_lock);
    while (!_error && _done<fence) {
        uint64_t now=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
        if (now>=deadline) break;
        uint64_t ns=MIN(deadline-now,2000000ull);
        struct timespec timeout={0,(long)ns};
        pthread_cond_timedwait_relative_np(&_progress,&_lock,&timeout);
        if (!_error && _done<fence && _signal.signaledValue>=fence) {
            pthread_mutex_unlock(&_lock);
            return [self early:fence];
        }
    }
    BOOL ok=!_error && _done>=fence;
    if (!ok && error) *error=_error ?: [NSError errorWithDomain:@"G3Timeline" code:1 userInfo:@{
        NSLocalizedDescriptionKey:@"Metal 4 queue did not complete the requested fence"}];
    pthread_mutex_unlock(&_lock);
    return ok;
}
@end

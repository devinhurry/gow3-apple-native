// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include "../packaging/ios/MobileLifecycle.h"
static uint64_t tick;
static uint64_t silenceClock(int unused) { (void)unused;return tick; }
#define clock_gettime_nsec_np silenceClock
#include "../packaging/ios/Audio.c"
#undef clock_gettime_nsec_np

struct Queue {
    OutputCallback callback; void *ctx;
    AudioQueueBufferRef buffers[SLOTS], ready[SLOTS];
    unsigned count,pending;
};
static struct Queue *last;
static unsigned creates,disposes,starts;
static bool allowCreate=true;
static G3MobileState scene={.active=true,.generation=1};
G3MobileState g3_mobile_state(void) {return scene;}
void g3_mobile_log(const char *fmt,...) {(void)fmt;}
bool g3_mobile_env_flag(const char *name) {(void)name;return true;}
OSStatus AudioQueueNewOutput(const AudioStreamBasicDescription *format,OutputCallback cb,void *ctx,void *loop,void *mode,UInt32 flags,AudioQueueRef *out) {
    (void)loop;(void)mode;(void)flags;
    assert(format->mSampleRate==48000);
    ++creates;
    if(!allowCreate) return -50;
    last=*out=calloc(1,sizeof(*last));last->callback=cb;last->ctx=ctx;
    return 0;
}
OSStatus AudioQueueAllocateBuffer(AudioQueueRef q,UInt32 bytes,AudioQueueBufferRef *out) {
    *out=calloc(1,sizeof(**out));q->buffers[q->count++]=*out;
    (*out)->mAudioData=malloc(bytes);(*out)->mAudioDataBytesCapacity=bytes;
    return 0;
}
OSStatus AudioQueueDispose(AudioQueueRef q,int immediate) {
    assert(immediate);
    ++disposes;
    // Simulate the old callback completing while synchronous disposal drains.
    for(unsigned i=0;i<q->pending;i++) q->callback(q->ctx,q,q->ready[i]);
    for(unsigned i=0;i<q->count;i++){free(q->buffers[i]->mAudioData);free(q->buffers[i]);}
    if(last==q) last=NULL;
    free(q);
    return 0;
}
OSStatus AudioQueueEnqueueBuffer(AudioQueueRef q,AudioQueueBufferRef b,UInt32 a,void *p) {
    (void)a;(void)p;
    assert(q->pending<SLOTS);
    for(UInt32 i=0;i<b->mAudioDataByteSize;i++) assert(((const unsigned char *)b->mAudioData)[i]==0);
    q->ready[q->pending++]=b;
    return 0;
}
OSStatus AudioQueueStart(AudioQueueRef q,void *p) {(void)q;(void)p;++starts;return 0;}
OSStatus AudioQueueGetProperty(AudioQueueRef q,UInt32 id,void *val,UInt32 *size) {
    (void)q;assert(id==kAudioQueueProperty_IsRunning && *size==sizeof(UInt32));*(UInt32 *)val=1;return 0;
}
int main(void) {
    const unsigned char silent[1024]={0};
    G3Audio *a=g3_audio_open(2,0,256);
    assert(a && !g3_audio_write(a,silent,sizeof silent) && !creates);
    g3_audio_set_output_ready(true);
    for(unsigned i=0;i<SLOTS;i++) assert(g3_audio_write(a,silent,sizeof silent));
    assert(g3_audio_queued(a)==SLOTS*sizeof silent && starts==1 && creates==1);
    assert(!g3_audio_write(a,silent,sizeof silent) && a->rejectedFull==1);
    g3_audio_set_output_ready(false);
    assert(!g3_audio_queued(a) && !g3_audio_write(a,silent,sizeof silent) && creates==1);
    g3_audio_set_output_ready(true);
    assert(g3_audio_write(a,silent,sizeof silent) && starts==2 && disposes==1);
    assert(g3_audio_queued(a)==sizeof silent);
    // Next checks see no returned buffers despite a running device.
    tick=100000000;assert(g3_audio_write(a,silent,sizeof silent));
    tick=500000000;assert(g3_audio_write(a,silent,sizeof silent));
    tick=1700000000;assert(!g3_audio_write(a,silent,sizeof silent) && a->startFailed);
    tick=2800000000;assert(g3_audio_write(a,silent,sizeof silent) && starts==3 && disposes==2);
    assert(g3_audio_queued(a)==sizeof silent);
    g3_audio_set_output_ready(false);g3_audio_set_output_ready(true);allowCreate=false;
    tick=4000000000;assert(!g3_audio_write(a,silent,sizeof silent));
    tick=5100000000;assert(!g3_audio_write(a,silent,sizeof silent));
    tick=6200000000;assert(!g3_audio_write(a,silent,sizeof silent));
    const unsigned attempts=creates;
    tick=9000000000;assert(!g3_audio_write(a,silent,sizeof silent) && creates==attempts);
    g3_audio_set_output_ready(false);g3_audio_set_output_ready(true);allowCreate=true;
    assert(g3_audio_write(a,silent,sizeof silent) && creates==attempts+1);
    g3_audio_close(a);
}

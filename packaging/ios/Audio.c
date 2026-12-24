// SPDX-License-Identifier: GPL-2.0-or-later
#include "Audio.h"
#include "MobileLifecycle.h"
#include "MobileLog.h"
#include "MobileEnv.h"
#include <time.h>
#include <AudioToolbox/AudioToolbox.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { SLOTS=8 };
typedef struct {
    AudioQueueBufferRef buffer;
    atomic_bool busy;
} Slot;
typedef struct {
    AudioQueueRef queue;
    Slot slots[SLOTS];
    atomic_int queued;
    int started;
#if TARGET_OS_IOS
    atomic_uint callbacks;
    atomic_bool claimed;
#endif
} G3AudioDevice;
struct G3Audio {
    G3AudioDevice *device;
#if TARGET_OS_IOS
    AudioStreamBasicDescription pcm;
    UInt32 bufferBytes;
    uint64_t generation, outputEpoch, retryAt, nextHealth, lastProgress, nextStats;
    uint32_t lastReturn, failures, rejectedFull, emptyBeforeWrite, accepted;
    bool startFailed, watchdogFailed, invalidated, stats, retryLogged;
#else
    G3AudioDevice macDevice;
#endif
};

#if TARGET_OS_IOS
static _Atomic uint64_t outputEpoch;
// Even epochs park the device. Scene state is independent from audio session
// interruptions (an interruption need not interrupt Metal or the guest timer).
void g3_audio_set_output_ready(bool ready) {
    uint64_t old=atomic_load_explicit(&outputEpoch,memory_order_relaxed);
    if ((old&1)!=ready) atomic_store_explicit(&outputEpoch,old+1,memory_order_release);
}
static uint64_t audioEpoch(void) {
    return atomic_load_explicit(&outputEpoch,memory_order_acquire);
}
#endif

static void returned(void *context, AudioQueueRef queue, AudioQueueBufferRef buffer) {
    (void)queue;
    G3AudioDevice *device=context;
    Slot *slot=buffer->mUserData;
    atomic_fetch_sub(&device->queued,(int)buffer->mAudioDataByteSize);
    atomic_store(&slot->busy,0);
#if TARGET_OS_IOS
    atomic_fetch_add_explicit(&device->callbacks,1,memory_order_release);
#endif
}

#if TARGET_OS_IOS
// The guest has at most 25 simultaneous ports. An iOS server invalidation
// can leave us unable to prove an old callback has quiesced; those contexts
// remain in a bounded static quarantine and are never attached to a new
// queue. No callback has a pointer to a guest port's lifetime or its successor.
enum { DeviceContexts=128 };
static G3AudioDevice devices[DeviceContexts];
static G3AudioDevice *acquireDevice(void) {
    for(unsigned i=0;i<DeviceContexts;++i) {
        G3AudioDevice *device=&devices[i];
        bool available=false;
        if(!atomic_compare_exchange_strong(&device->claimed,&available,true)) continue;
        device->queue=NULL;
        device->started=0;
        atomic_store(&device->queued,0);
        atomic_store(&device->callbacks,0);
        for(unsigned j=0;j<SLOTS;++j) {
            device->slots[j].buffer=NULL;
            atomic_store(&device->slots[j].busy,0);
        }
        return device;
    }
    return NULL;
}
static void retireDevice(G3Audio *audio) {
    G3AudioDevice *device=audio->device;
    audio->device=NULL;
    if(!device) return;
    OSStatus status=device->queue ? AudioQueueDispose(device->queue,true) : 0;
    if(status) {
        g3_mobile_log("audio-queue-retired-quarantined code=%d invalidated=%d",(int)status,
                      status==kAudioQueueErr_QueueInvalidated);
        return; // Even an already-dispatched callback retains valid state.
    }
    atomic_store_explicit(&device->claimed,false,memory_order_release);
}
#endif

void g3_audio_close(G3Audio *audio) {
    if (!audio) return;
#if TARGET_OS_IOS
    retireDevice(audio);
#else
    if (audio->device && audio->device->queue) AudioQueueDispose(audio->device->queue,true);
#endif
    free(audio);
}

#if TARGET_OS_IOS
static OSStatus resetQueue(G3Audio *audio, uint64_t generation, uint64_t epoch) {
    retireDevice(audio);
    G3AudioDevice *device=audio->device=acquireDevice();
    if(!device) return -108; // no context can safely be reused
    OSStatus status=AudioQueueNewOutput(&audio->pcm,returned,device,NULL,NULL,0,&device->queue);
    if (status) return status;
    for (int i=0;i<SLOTS;++i) {
        Slot *slot=&device->slots[i];
        status=AudioQueueAllocateBuffer(device->queue,audio->bufferBytes,&slot->buffer);
        if (status) return status;
        slot->buffer->mUserData=slot;
    }
    audio->generation=generation;
    audio->outputEpoch=epoch;
    audio->lastReturn=0;
    audio->lastProgress=audio->nextHealth=0;
    audio->startFailed=audio->watchdogFailed=audio->invalidated=false;
    return 0;
}

enum { G3AudioRetries=3 };
static void retryQueue(G3Audio *audio,OSStatus status,const char *stage,uint64_t now,bool watchdog) {
    audio->startFailed=true;
    audio->invalidated=status==kAudioQueueErr_QueueInvalidated;
    audio->watchdogFailed=watchdog && !audio->invalidated;
    if(audio->failures<G3AudioRetries) ++audio->failures;
    // Short initial retries; if a route remains bad, probe at most twice a
    // minute, only while session/scene/user intent permit output.
    audio->retryAt=now+(audio->failures<G3AudioRetries ? 1000000000ull : 30000000000ull);
    if(audio->invalidated) retireDevice(audio);
    audio->retryLogged=true;
    g3_mobile_log("audio-queue-error stage=%s code=%d mode=%s invalidated=%d",stage,(int)status,
                  audio->failures<G3AudioRetries ? "retry" : "half-open",audio->invalidated);
}
static bool cancelRecoveredWatchdog(G3Audio *audio,uint64_t now) {
    G3AudioDevice *device=audio->device;
    if(!audio->watchdogFailed || !device || !device->started) return false;
    UInt32 running=0,size=sizeof running;
    if(AudioQueueGetProperty(device->queue,kAudioQueueProperty_IsRunning,&running,&size)!=0 || !running)
        return false;
    // Completion may have arrived during the check itself.
    uint32_t completion=atomic_load_explicit(&device->callbacks,memory_order_acquire);
    if(completion==audio->lastReturn) return false;
    audio->lastReturn=completion;
    audio->lastProgress=now;
    audio->failures=0;
    audio->startFailed=audio->watchdogFailed=audio->retryLogged=false;
    g3_mobile_log("audio-queue-recovered-during-backoff");
    return true;
}
static void observeQueue(G3Audio *audio,uint64_t now) {
    G3AudioDevice *device=audio->device;
    if(now<audio->nextHealth) return;
    audio->nextHealth=now+250000000;
    uint32_t completion=atomic_load_explicit(&device->callbacks,memory_order_acquire);
    bool progressed=completion!=audio->lastReturn;
    if(progressed || !audio->lastProgress || atomic_load(&device->queued)==0) {
        audio->lastReturn=completion;
        audio->lastProgress=now;
        if(audio->failures && progressed) {
            audio->failures=0;
            if(audio->retryLogged) g3_mobile_log("audio-queue-recovered callbacks=%u",completion);
            audio->retryLogged=false;
        }
    } else if(device->started && atomic_load(&device->queued)>0 && now-audio->lastProgress>=1000000000) {
        UInt32 running=0,size=sizeof running;
        OSStatus status=AudioQueueGetProperty(device->queue,kAudioQueueProperty_IsRunning,&running,&size);
        retryQueue(audio,status,status ? "watchdog-property" : running ? "watchdog-no-callback" : "watchdog-not-running",now,true);
    }
    if(audio->device && audio->stats && now>=audio->nextStats) {
        audio->nextStats=now+5000000000;
        g3_mobile_log("audio-queue-stats frames=%u accepted=%u empty=%u full=%u queuedBytes=%d callbacksTotal=%u",
            audio->bufferBytes/audio->pcm.mBytesPerFrame,audio->accepted,audio->emptyBeforeWrite,
            audio->rejectedFull,atomic_load(&device->queued),completion);
        audio->accepted=audio->emptyBeforeWrite=audio->rejectedFull=0;
    }
}
#endif

G3Audio *g3_audio_open(int channels, int floating, int frames) {
    G3Audio *audio=calloc(1,sizeof(*audio));
    if (!audio) return NULL;
    UInt32 width=floating ? 4 : 2;
    AudioStreamBasicDescription pcm={
        .mSampleRate=48000,.mFormatID=kAudioFormatLinearPCM,
        .mFormatFlags=kAudioFormatFlagIsPacked | (floating ? kAudioFormatFlagIsFloat : kAudioFormatFlagIsSignedInteger),
        .mBytesPerPacket=width*channels,.mFramesPerPacket=1,
        .mBytesPerFrame=width*channels,.mChannelsPerFrame=channels,.mBitsPerChannel=width*8
    };
#if TARGET_OS_IOS
    audio->pcm=pcm;
    audio->bufferBytes=frames*pcm.mBytesPerFrame;
    audio->stats=g3_mobile_env_flag("GOW3_AUDIO_STATS");
    // Initial setup/recovery is lazy; don't open a new queue while inactive.
    return audio;
#else
    G3AudioDevice *device=audio->device=&audio->macDevice;
    if (AudioQueueNewOutput(&pcm,returned,device,NULL,NULL,0,&device->queue)) goto fail;
    for (int i=0;i<SLOTS;i++) {
        Slot *slot=&device->slots[i];
        if (AudioQueueAllocateBuffer(device->queue,frames*pcm.mBytesPerFrame,&slot->buffer)) goto fail;
        slot->buffer->mUserData=slot;
    }
    return audio;
fail:
    g3_audio_close(audio);
    return NULL;
#endif
}

int g3_audio_queued(G3Audio *audio) {
#if TARGET_OS_IOS
    G3MobileState scene=g3_mobile_state();
    uint64_t epoch=audioEpoch();
    if (!scene.active || !(epoch&1) || audio->startFailed || audio->generation!=scene.generation ||
        audio->outputEpoch!=epoch) return 0;
#endif
    return audio->device ? atomic_load(&audio->device->queued) : 0;
}

int g3_audio_write(G3Audio *audio,const void *samples,int bytes) {
#if TARGET_OS_IOS
    G3MobileState scene=g3_mobile_state();
    uint64_t epoch=audioEpoch();
    bool replaced=audio->generation!=scene.generation || audio->outputEpoch!=epoch;
    if(replaced) {
        // Invalidate the old generation even while parked, on the producer
        // and never synchronously from an AVAudioSession/UI notification.
        retireDevice(audio);
        audio->failures=0;
        audio->retryLogged=audio->watchdogFailed=audio->invalidated=false;
        audio->generation=scene.generation;
        audio->outputEpoch=epoch;
        audio->startFailed=true;
        audio->retryAt=0;
    }
    if (!scene.active || !(epoch&1)) return 0;
    uint64_t now=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if(audio->startFailed) {
        if(now<audio->retryAt) return 0;
        if(!cancelRecoveredWatchdog(audio,now)) {
            OSStatus status=resetQueue(audio,scene.generation,epoch);
            if(status) { retryQueue(audio,status,"create",now,false); return 0; }
        }
    }
    G3MobileState current=g3_mobile_state();
    if(!current.active || current.generation!=scene.generation || audioEpoch()!=epoch) return 0;
    observeQueue(audio,now);
    if(audio->startFailed) return 0;
    if(audio->stats && !atomic_load(&audio->device->queued)) ++audio->emptyBeforeWrite;
#endif
    G3AudioDevice *device=audio->device;
    if (!samples || bytes<=0 || (unsigned)bytes>device->slots[0].buffer->mAudioDataBytesCapacity) return 0;
    for (int i=0;i<SLOTS;++i) {
        Slot *slot=device->slots+i;
        if (atomic_exchange(&slot->busy,1)) continue;
#if TARGET_OS_IOS
        if(audioEpoch()!=epoch) { atomic_store(&slot->busy,0); return 0; }
#endif
        memcpy(slot->buffer->mAudioData,samples,bytes);
        slot->buffer->mAudioDataByteSize=bytes;
        atomic_fetch_add(&device->queued,bytes);
        OSStatus enqueue=AudioQueueEnqueueBuffer(device->queue,slot->buffer,0,NULL);
        if (enqueue) {
            // No device callback occurs for a rejected enqueue.
            atomic_fetch_sub(&device->queued,(int)slot->buffer->mAudioDataByteSize);
            atomic_store(&slot->busy,0);
#if TARGET_OS_IOS
            retryQueue(audio,enqueue,"enqueue",now,false);
#endif
            return 0;
        }
        if (!device->started) {
#if TARGET_OS_IOS
            if(audioEpoch()!=epoch || !g3_mobile_state().active) return 0;
#endif
            OSStatus start=AudioQueueStart(device->queue,NULL);
            device->started=!start;
#if TARGET_OS_IOS
            if(start) { retryQueue(audio,start,"start",now,false); return 0; }
            g3_mobile_log("audio-queue-start frames=%u epoch=%llu",
                audio->bufferBytes/audio->pcm.mBytesPerFrame,(unsigned long long)epoch);
#endif
        }
#if TARGET_OS_IOS
        if(audio->stats && device->started) ++audio->accepted;
#endif
        return device->started;
    }
#if TARGET_OS_IOS
    if(audio->stats) ++audio->rejectedFull;
#endif
    return 0;
}

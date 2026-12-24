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
struct G3Audio {
    AudioQueueRef queue;
    Slot slots[SLOTS];
    atomic_int queued;
    int started;
#if TARGET_OS_IOS
    AudioStreamBasicDescription pcm;
    UInt32 bufferBytes;
    uint64_t generation, outputEpoch, retryAt, nextHealth, lastProgress, nextStats;
    uint32_t lastReturn, failures, rejectedFull, emptyBeforeWrite, accepted;
    atomic_uint callbacks;
    bool startFailed, stats, retryLogged;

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
    G3Audio *audio=context;
    Slot *slot=buffer->mUserData;
    atomic_fetch_sub(&audio->queued,(int)buffer->mAudioDataByteSize);
    atomic_store(&slot->busy,0);
#if TARGET_OS_IOS
    atomic_fetch_add_explicit(&audio->callbacks,1,memory_order_relaxed);
#endif
}

void g3_audio_close(G3Audio *audio) {
    if (!audio) return;
    if (audio->queue) {
        OSStatus status=AudioQueueDispose(audio->queue,true);
#if TARGET_OS_IOS
        if(status) {
            // An unresolved old callback still owns this context. Do not
            // release its memory unless the synchronous dispose succeeded.
            g3_mobile_log("audio-queue-dispose-error stage=close code=%d",(int)status);
            return;
        }
#else
        (void)status;
#endif
    }
    free(audio);
}

#if TARGET_OS_IOS
static OSStatus resetQueue(G3Audio *audio, uint64_t generation, uint64_t epoch) {
    if (audio->queue) {
        // Synchronous dispose on the audio producer, never on UIKit. It
        // finishes old callbacks before this generation reuses their Slots.
        OSStatus status=AudioQueueDispose(audio->queue,true);
        if (status) return status;
        audio->queue=NULL;
    }
    atomic_store(&audio->queued,0);
    audio->started=0;
    audio->startFailed=false;
    for (int i=0;i<SLOTS;++i) {
        audio->slots[i].buffer=NULL;
        atomic_store(&audio->slots[i].busy,0);
    }
    OSStatus status=AudioQueueNewOutput(&audio->pcm,returned,audio,NULL,NULL,0,&audio->queue);
    if (status) return status;
    for (int i=0;i<SLOTS;++i) {
        Slot *slot=&audio->slots[i];
        status=AudioQueueAllocateBuffer(audio->queue,audio->bufferBytes,&slot->buffer);
        if (status) return status;
        slot->buffer->mUserData=slot;
    }
    audio->generation=generation;
    audio->outputEpoch=epoch;
    audio->lastReturn=atomic_load_explicit(&audio->callbacks,memory_order_relaxed);
    audio->lastProgress=audio->nextHealth=0;
    return 0;
}

enum { G3AudioRetries=3 };
static void retryQueue(G3Audio *audio,OSStatus status,const char *stage,uint64_t now) {
    audio->startFailed=true;
    audio->retryAt=now+1000000000;
    if(audio->failures<G3AudioRetries) ++audio->failures;
    audio->retryLogged=true;
    g3_mobile_log("audio-queue-error stage=%s code=%d attempts=%u/%u",stage,(int)status,
                  audio->failures,G3AudioRetries);
}
static void observeQueue(G3Audio *audio,uint64_t now) {
    if(now<audio->nextHealth) return;
    audio->nextHealth=now+250000000;
    uint32_t completion=atomic_load_explicit(&audio->callbacks,memory_order_relaxed);
    bool progressed=completion!=audio->lastReturn;
    if(progressed || !audio->lastProgress || atomic_load(&audio->queued)==0) {
        audio->lastReturn=completion;
        audio->lastProgress=now;
        if(audio->failures && progressed) {
            audio->failures=0;
            if(audio->retryLogged) g3_mobile_log("audio-queue-recovered callbacks=%u",completion);
            audio->retryLogged=false;
        }
    } else if(audio->started && atomic_load(&audio->queued)>0 && now-audio->lastProgress>=1000000000) {
        UInt32 running=0,size=sizeof running;
        OSStatus status=AudioQueueGetProperty(audio->queue,kAudioQueueProperty_IsRunning,&running,&size);
        retryQueue(audio,status,status ? "watchdog-property" : running ? "watchdog-no-callback" : "watchdog-not-running",now);
    }
    if(audio->stats && now>=audio->nextStats) {
        audio->nextStats=now+5000000000;
        g3_mobile_log("audio-queue-stats frames=%u accepted=%u empty=%u full=%u queuedBytes=%d callbacksTotal=%u",
            audio->bufferBytes/audio->pcm.mBytesPerFrame,audio->accepted,audio->emptyBeforeWrite,
            audio->rejectedFull,atomic_load(&audio->queued),completion);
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
    if (AudioQueueNewOutput(&pcm,returned,audio,NULL,NULL,0,&audio->queue)) goto fail;
    for (int i=0;i<SLOTS;i++) {
        Slot *slot=&audio->slots[i];
        if (AudioQueueAllocateBuffer(audio->queue,frames*pcm.mBytesPerFrame,&slot->buffer)) goto fail;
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
    return atomic_load(&audio->queued);
}

int g3_audio_write(G3Audio *audio,const void *samples,int bytes) {
#if TARGET_OS_IOS
    G3MobileState scene=g3_mobile_state();
    uint64_t epoch=audioEpoch();
    if (!scene.active || !(epoch&1)) return 0; // game keeps its silent timer pacing
    uint64_t now=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    bool replaced=audio->generation!=scene.generation || audio->outputEpoch!=epoch;
    if(replaced) {
        audio->failures=0;
        audio->retryLogged=false;
        // Record the wanted epoch before attempting it, including failures.
        audio->generation=scene.generation;
        audio->outputEpoch=epoch;
        audio->startFailed=true;
        audio->retryAt=0;
    }
    if(audio->startFailed) {
        if(audio->failures>=G3AudioRetries || now<audio->retryAt) return 0;
        OSStatus status=resetQueue(audio,scene.generation,epoch);
        if (status) { retryQueue(audio,status,"create",now); return 0; }
    }
    // Re-read the independent gate after synchronous allocation/disposal.
    G3MobileState current=g3_mobile_state();
    if (!current.active || current.generation!=scene.generation || audioEpoch()!=epoch) return 0;
    observeQueue(audio,now);
    if(audio->startFailed) return 0;
    if(audio->stats && !atomic_load(&audio->queued)) ++audio->emptyBeforeWrite;
#endif
    if (!samples || bytes<=0 || (unsigned)bytes>audio->slots[0].buffer->mAudioDataBytesCapacity) return 0;
    for (int i=0;i<SLOTS;++i) {
        Slot *slot=audio->slots+i;
        if (atomic_exchange(&slot->busy,1)) continue;
        memcpy(slot->buffer->mAudioData,samples,bytes);
        slot->buffer->mAudioDataByteSize=bytes;
        atomic_fetch_add(&audio->queued,bytes);
        OSStatus enqueue=AudioQueueEnqueueBuffer(audio->queue,slot->buffer,0,NULL);
        if (enqueue) {
            // No device callback occurs for a rejected enqueue.
            atomic_fetch_sub(&audio->queued,(int)slot->buffer->mAudioDataByteSize);
            atomic_store(&slot->busy,0);
#if TARGET_OS_IOS
            retryQueue(audio,enqueue,"enqueue",now);
#endif
            return 0;
        }
        if (!audio->started) {
#if TARGET_OS_IOS
            if(audioEpoch()!=epoch || !g3_mobile_state().active) return 0;
#endif
            OSStatus start=AudioQueueStart(audio->queue,NULL);
            audio->started=!start;
#if TARGET_OS_IOS
            if (start) retryQueue(audio,start,"start",now);
            else g3_mobile_log("audio-queue-start frames=%u epoch=%llu",
                audio->bufferBytes/audio->pcm.mBytesPerFrame,(unsigned long long)epoch);
#endif
        }
#if TARGET_OS_IOS
        if(audio->stats && audio->started) ++audio->accepted;
#endif
        return audio->started;
    }
#if TARGET_OS_IOS
    if(audio->stats) ++audio->rejectedFull;
#endif
    return 0;
}

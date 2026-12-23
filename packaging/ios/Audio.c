// SPDX-License-Identifier: GPL-2.0-or-later
#include "Audio.h"
#include "MobileLifecycle.h"
#include "MobileLog.h"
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
    uint64_t generation, retryAt;
    bool startFailed, retryLogged;
#endif
};

static void returned(void *context, AudioQueueRef queue, AudioQueueBufferRef buffer) {
    (void)queue;
    G3Audio *audio=context;
    Slot *slot=buffer->mUserData;
    atomic_fetch_sub(&audio->queued,(int)buffer->mAudioDataByteSize);
    atomic_store(&slot->busy,0);
}

void g3_audio_close(G3Audio *audio) {
    if (!audio) return;
    if (audio->queue) AudioQueueDispose(audio->queue,true);
    free(audio);
}

#if TARGET_OS_IOS
static OSStatus resetQueue(G3Audio *audio, uint64_t generation) {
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
    return 0;
}

static void retryQueue(G3Audio *audio,OSStatus status) {
    audio->startFailed=true;
    audio->retryAt=g3_mobile_active_ns()+1000000000;
    if (!audio->retryLogged) {
        g3_mobile_log("audio-queue-error recovery-scheduled code=%d",(int)status);
        audio->retryLogged=true;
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
    if (!scene.active || audio->startFailed || audio->generation!=scene.generation) return 0;
#endif
    return atomic_load(&audio->queued);
}

int g3_audio_write(G3Audio *audio,const void *samples,int bytes) {
#if TARGET_OS_IOS
    G3MobileState scene=g3_mobile_state();
    if (!scene.active) return 0;
    if (audio->generation!=scene.generation || audio->startFailed) {
        if (audio->startFailed && g3_mobile_active_ns()<audio->retryAt) return 0;
        OSStatus status=resetQueue(audio,scene.generation);
        if (status) { retryQueue(audio,status); return 0; }
    }
    // Resign can race queue creation. Don't start stale output; the next
    // active write will recreate it for a new generation.
    G3MobileState current=g3_mobile_state();
    if (!current.active || current.generation!=scene.generation) return 0;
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
            returned(audio,audio->queue,slot->buffer);
#if TARGET_OS_IOS
            retryQueue(audio,enqueue);
#endif
            return 0;
        }
        if (!audio->started) {
            OSStatus start=AudioQueueStart(audio->queue,NULL);
            audio->started=!start;
#if TARGET_OS_IOS
            if (start) retryQueue(audio,start);
            else if (audio->retryLogged) {
                g3_mobile_log("audio-queue-recovered");
                audio->retryLogged=false;
            }
#endif
        }
        return audio->started;
    }
    return 0;
}

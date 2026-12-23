// SPDX-License-Identifier: GPL-2.0-or-later
#include "Audio.h"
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
}

int g3_audio_queued(G3Audio *audio) { return atomic_load(&audio->queued); }

int g3_audio_write(G3Audio *audio,const void *samples,int bytes) {
    if (!samples || bytes<=0 || (unsigned)bytes>audio->slots[0].buffer->mAudioDataBytesCapacity) return 0;
    for (int i=0;i<SLOTS;++i) {
        Slot *slot=audio->slots+i;
        if (atomic_exchange(&slot->busy,1)) continue;
        memcpy(slot->buffer->mAudioData,samples,bytes);
        slot->buffer->mAudioDataByteSize=bytes;
        atomic_fetch_add(&audio->queued,bytes);
        if (AudioQueueEnqueueBuffer(audio->queue,slot->buffer,0,NULL)) {
            returned(audio,audio->queue,slot->buffer);
            return 0;
        }
        if (!audio->started) audio->started=!AudioQueueStart(audio->queue,NULL);
        return audio->started;
    }
    return 0;
}

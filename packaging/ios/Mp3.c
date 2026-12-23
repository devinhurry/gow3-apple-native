// SPDX-License-Identifier: GPL-2.0-or-later
#include <AudioToolbox/AudioToolbox.h>
#include "runtime.h"
#include <stdlib.h>

struct Mp3Decoder {
    AudioConverterRef converter;
    uint32_t rate, channels, samples;
};

Mp3Decoder *runtime_mp3_open(void) { return calloc(1,sizeof(Mp3Decoder)); }
void runtime_mp3_close(Mp3Decoder *d) {
    if (d && d->converter) AudioConverterDispose(d->converter);
    free(d);
}
void runtime_mp3_reset(Mp3Decoder *d) {
    if (d && d->converter) AudioConverterReset(d->converter);
}

typedef struct {
    const unsigned char *data;
    UInt32 channels;
    AudioStreamPacketDescription packet;
} Input;

static OSStatus feed(AudioConverterRef converter, UInt32 *packets, AudioBufferList *buffers,
                     AudioStreamPacketDescription **desc, void *opaque) {
    (void)converter;
    Input *in=opaque;
    if (!in->data || !*packets) { *packets=0; return noErr; }
    *packets=1;
    buffers->mNumberBuffers=1;
    buffers->mBuffers[0]=(AudioBuffer){in->channels,in->packet.mDataByteSize,(void *)in->data};
    if (desc) *desc=&in->packet;
    in->data=NULL;
    return noErr;
}

int runtime_mp3_decode(Mp3Decoder *d,const unsigned char *data,int size,float *pcm,int max_samples,int *channels) {
    Mp3Frame frame;
    if (!d || !data || size<4 || !pcm || !channels || max_samples<1 ||
        runtime_mp3_parse(data,size,0,1,&frame) || frame.frame_size>(unsigned)size ||
        !frame.num_channels || frame.num_channels>2 || frame.samples_per_channel>(unsigned)max_samples) return -1;
    if (!d->converter || d->rate!=frame.sample_rate || d->channels!=frame.num_channels ||
        d->samples!=frame.samples_per_channel) {
        if (d->converter) { AudioConverterDispose(d->converter); d->converter=NULL; }
        d->rate=frame.sample_rate;
        d->channels=frame.num_channels;
        d->samples=frame.samples_per_channel;
        AudioStreamBasicDescription src={.mFormatID=kAudioFormatMPEGLayer3,.mSampleRate=d->rate,
            .mChannelsPerFrame=d->channels,.mFramesPerPacket=d->samples};
        AudioStreamBasicDescription dst={.mFormatID=kAudioFormatLinearPCM,.mSampleRate=d->rate,
            .mFormatFlags=kAudioFormatFlagsNativeFloatPacked,.mBitsPerChannel=32,.mChannelsPerFrame=d->channels,
            .mBytesPerPacket=d->channels*4,.mBytesPerFrame=d->channels*4,.mFramesPerPacket=1};
        if (AudioConverterNew(&src,&dst,&d->converter)) return -1;
    }
    Input source={data,d->channels,{0,0,(UInt32)frame.frame_size}};
    UInt32 samples=d->samples;
    AudioBufferList output={1,{{d->channels,samples*d->channels*4,pcm}}};
    if (AudioConverterFillComplexBuffer(d->converter,feed,&source,&samples,&output,NULL)) return -1;
    *channels=(int)d->channels;
    return (int)samples;
}

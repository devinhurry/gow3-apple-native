// SPDX-License-Identifier: GPL-2.0-or-later
// Audio session policy adapted from nxnative 7385d9c7 front_ios_audio_session
// and front_ios_audio_watch. GOW3 keeps its PS4 pacing when output is parked.
#import <AVFAudio/AVFAudio.h>
#include "Audio.h"
#include "AudioSessionPolicy.h"

static G3AudioIntent g3AudioIntent;
static BOOL g3AudioSessionOwned;
static void g3ApplyAudioSession(unsigned attempt) {
    if(!g3AudioWantsOutput(g3AudioIntent)) {
        g3_audio_set_output_ready(false);
        return;
    }
    AVAudioSession *session=AVAudioSession.sharedInstance;
    NSError *error=nil;
    BOOL category=[session setCategory:AVAudioSessionCategoryPlayback error:&error];
    if(!category) g3_mobile_log("audio-session-category-error code=%ld",(long)error.code);
    error=nil;
    if(![session setPreferredSampleRate:48000 error:&error])
        g3_mobile_log("audio-session-rate-preference-error code=%ld",(long)error.code);
    error=nil;
    if(![session setPreferredIOBufferDuration:.005 error:&error])
        g3_mobile_log("audio-session-quantum-preference-error code=%ld",(long)error.code);
    error=nil;
    BOOL activated=[session setActive:YES error:&error];
    g3_audio_set_output_ready(activated);
    if(activated) {
        g3AudioSessionOwned=YES;
        g3_mobile_log("audio-session-active categoryPlayback=%d sampleRate=%.0f ioMs=%.2f outputs=%lu",
                      category,session.sampleRate,session.IOBufferDuration*1000,
                      (unsigned long)session.currentRoute.outputs.count);
        return;
    }
    g3_mobile_log("audio-session-activation-error code=%ld retry=%u",(long)error.code,attempt);
    if(attempt>=3) return;
    uint64_t revision=g3AudioIntent.revision;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(NSEC_PER_SEC/2)<<attempt),dispatch_get_main_queue(),^{
        if(revision==g3AudioIntent.revision) g3ApplyAudioSession(attempt+1);
    });
}
static void g3AudioSessionWatch(void) {
    static dispatch_once_t once;
    dispatch_once(&once,^{
        NSNotificationCenter *center=NSNotificationCenter.defaultCenter;
        NSOperationQueue *main=NSOperationQueue.mainQueue;
        [center addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:main usingBlock:^(NSNotification *n){
            NSNumber *type=n.userInfo[AVAudioSessionInterruptionTypeKey];
            if(!type) return;
            if(type.unsignedIntegerValue!=AVAudioSessionInterruptionTypeBegan &&
               type.unsignedIntegerValue!=AVAudioSessionInterruptionTypeEnded) return;
            BOOL began=type.unsignedIntegerValue==AVAudioSessionInterruptionTypeBegan;
            BOOL resume=([n.userInfo[AVAudioSessionInterruptionOptionKey] unsignedIntegerValue]&
                         AVAudioSessionInterruptionOptionShouldResume)!=0;
            if(g3AudioIntent.playing)
                g3_mobile_log("audio-interruption-%s shouldResume=%d",began?"began":"ended",resume);
            if(g3AudioInterrupt(&g3AudioIntent,began,resume)) g3ApplyAudioSession(0);
        }];
        [center addObserverForName:AVAudioSessionMediaServicesWereLostNotification object:nil queue:main usingBlock:^(NSNotification *n){
            (void)n;
            if(g3AudioIntent.playing) g3_mobile_log("audio-media-services-lost");
            g3AudioIntent.mediaLost=true;
            g3AudioSessionOwned=NO;
            ++g3AudioIntent.revision;
            g3_audio_set_output_ready(false);
        }];
        [center addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:main usingBlock:^(NSNotification *n){
            (void)n;
            if(g3AudioIntent.playing) g3_mobile_log("audio-media-services-reset");
            g3AudioIntent.mediaLost=false;
            ++g3AudioIntent.revision;
            g3_audio_set_output_ready(false);
            g3ApplyAudioSession(0);
        }];
        [center addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:main usingBlock:^(NSNotification *n){
            if(!g3AudioIntent.playing) return;
            AVAudioSession *s=AVAudioSession.sharedInstance;
            g3_mobile_log("audio-route-changed reason=%lu sampleRate=%.0f ioMs=%.2f outputs=%lu",
                (unsigned long)[n.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue],
                s.sampleRate,s.IOBufferDuration*1000,(unsigned long)s.currentRoute.outputs.count);
            // Observe only. We never choose a speaker, Bluetooth route or volume.
        }];
    });
}
static void g3AudioSessionSetRunning(bool playing) {
    g3AudioSessionWatch();
    if(!g3AudioSetPlaying(&g3AudioIntent,playing)) return;
    g3ApplyAudioSession(0);
    if(!playing && g3AudioSessionOwned) {
        NSError *error=nil;
        if(![AVAudioSession.sharedInstance setActive:NO
                   withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation error:&error])
            g3_mobile_log("audio-session-deactivate-error code=%ld",(long)error.code);
        g3AudioSessionOwned=NO;
    }
}
static void g3AudioSessionScene(bool active) {
    if(g3AudioSetScene(&g3AudioIntent,active)) g3ApplyAudioSession(0);
}

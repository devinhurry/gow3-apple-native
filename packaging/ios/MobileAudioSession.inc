// SPDX-License-Identifier: GPL-2.0-or-later
// Audio session policy adapted from nxnative 7385d9c7 front_ios_audio_session
// and front_ios_audio_watch. GOW3 keeps its PS4 pacing when output is parked.
#import <AVFAudio/AVFAudio.h>
#include "Audio.h"
#include "AudioSessionPolicy.h"

static G3AudioIntent g3AudioIntent;
static BOOL g3AudioSessionOwned,g3AudioSessionReady;
static NSString *const G3AudioResumeChanged=@"G3AudioResumeChanged";
static void g3AudioPublishResume(void) {
    [NSNotificationCenter.defaultCenter postNotificationName:G3AudioResumeChanged object:nil];
}
static BOOL g3AudioResumeVisible(void) { return g3AudioCanResume(g3AudioIntent); }

static void g3ApplyAudioSession(unsigned attempt) {
    const BOOL probe=g3AudioIntent.resumeProbe;
    if(!probe && !g3AudioWantsOutput(g3AudioIntent)) {
        g3AudioSessionReady=NO;
        g3_audio_set_output_ready(false);
        g3AudioPublishResume();
        return;
    }
    g3AudioPublishResume();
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
    if(probe) g3AudioCompleteProbe(&g3AudioIntent,activated);
    g3AudioSessionReady=activated && g3AudioWantsOutput(g3AudioIntent);
    g3_audio_set_output_ready(g3AudioSessionReady);
    if(probe) g3AudioPublishResume();
    if(activated) {
        g3AudioSessionOwned=YES;
        g3_mobile_log("audio-session-active categoryPlayback=%d sampleRate=%.0f ioMs=%.2f outputs=%lu",
                      category,session.sampleRate,session.IOBufferDuration*1000,
                      (unsigned long)session.currentRoute.outputs.count);
        return;
    }
    g3_mobile_log("audio-session-activation-error code=%ld retry=%u",(long)error.code,attempt);
    if(probe) return; // An explicit recovery against an outstanding interruption is one attempt.
    // Three short retries, then half-open at most twice a minute. Any
    // interruption/hold/scene change cancels an older scheduled attempt.
    uint64_t revision=g3AudioIntent.revision;
    uint64_t delay=attempt<3 ? ((NSEC_PER_SEC/2)<<attempt) : 30*NSEC_PER_SEC;
    unsigned next=attempt<3 ? attempt+1 : attempt;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay),dispatch_get_main_queue(),^{
        if(revision==g3AudioIntent.revision && g3AudioWantsOutput(g3AudioIntent)) g3ApplyAudioSession(next);
    });
}
static BOOL g3BuiltInAudioRoute(AVAudioSessionRouteDescription *route) {
    for(AVAudioSessionPortDescription *port in route.outputs)
        if([port.portType isEqualToString:AVAudioSessionPortBuiltInSpeaker] ||
           [port.portType isEqualToString:AVAudioSessionPortBuiltInReceiver]) return YES;
    return NO;
}
static BOOL g3ExternalAudioRoute(AVAudioSessionRouteDescription *route) {
    for(AVAudioSessionPortDescription *port in route.outputs)
        if(![port.portType isEqualToString:AVAudioSessionPortBuiltInSpeaker] &&
           ![port.portType isEqualToString:AVAudioSessionPortBuiltInReceiver]) return YES;
    return NO;
}
static void g3AudioUserResume(void) {
    if(g3AudioResumeExplicit(&g3AudioIntent)) g3ApplyAudioSession(0);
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
            g3AudioIntent.resumeProbe=false;
            g3AudioSessionReady=NO;
            g3AudioSessionOwned=NO;
            ++g3AudioIntent.revision;
            g3_audio_set_output_ready(false);
            g3AudioPublishResume();
        }];
        [center addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:main usingBlock:^(NSNotification *n){
            (void)n;
            if(g3AudioIntent.playing) g3_mobile_log("audio-media-services-reset");
            g3AudioIntent.mediaLost=false;
            // Apple treats a media-server reset as a fresh setup. Do not
            // restart the user's playback until a new explicit Resume/Play.
            (void)g3AudioHold(&g3AudioIntent);
            ++g3AudioIntent.revision;
            g3_audio_set_output_ready(false);
            g3ApplyAudioSession(0);
        }];
        [center addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:main usingBlock:^(NSNotification *n){
            if(!g3AudioIntent.playing) return;
            AVAudioSession *s=AVAudioSession.sharedInstance;
            AVAudioSessionRouteDescription *previous=n.userInfo[AVAudioSessionRouteChangePreviousRouteKey];
            NSUInteger reason=[n.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue];
            if(reason==AVAudioSessionRouteChangeReasonOldDeviceUnavailable &&
               (!previous || g3ExternalAudioRoute(previous)) && g3BuiltInAudioRoute(s.currentRoute) &&
               g3AudioHold(&g3AudioIntent)) {
                g3ApplyAudioSession(0);
                g3_mobile_log("audio-route-held-private-device-disconnected");
            }
            g3_mobile_log("audio-route-changed reason=%lu sampleRate=%.0f ioMs=%.2f outputs=%lu",
                (unsigned long)reason,s.sampleRate,s.IOBufferDuration*1000,(unsigned long)s.currentRoute.outputs.count);
            if(reason==AVAudioSessionRouteChangeReasonNewDeviceAvailable && s.currentRoute.outputs.count &&
               g3AudioWantsOutput(g3AudioIntent)) {
                NSMutableSet *before=[NSMutableSet set],*after=[NSMutableSet set];
                for(AVAudioSessionPortDescription *p in previous.outputs) if(p.UID) [before addObject:p.UID];
                for(AVAudioSessionPortDescription *p in s.currentRoute.outputs) if(p.UID) [after addObject:p.UID];
                if(after.count && ![after isEqualToSet:before]) {
                    g3_audio_wake_recovery();
                    if(!g3AudioSessionReady) {
                        uint64_t revision=++g3AudioIntent.revision;
                        dispatch_async(dispatch_get_main_queue(), ^{
                            if(revision==g3AudioIntent.revision && !g3AudioSessionReady &&
                               g3AudioWantsOutput(g3AudioIntent)) g3ApplyAudioSession(0);
                        });
                    }
                }
            }
            // Never force a route or unpark to the speaker. Recoverable route
            // churn without a private-output loss uses the paced half-open.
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

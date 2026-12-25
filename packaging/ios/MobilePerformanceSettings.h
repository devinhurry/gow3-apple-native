// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#include "MobileEnv.h"

static NSString *const G3PerformanceDiagnosticsKey=@"G3PrePlayPerformanceDiagnostics";

static inline int g3PerformanceDiagnosticsChoice(NSUserDefaults *defaults) {
    id value=[defaults objectForKey:G3PerformanceDiagnosticsKey];
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)==CFBooleanGetTypeID() ? [value boolValue] : -1;
}

static inline bool g3PerformanceDiagnosticsOn(NSUserDefaults *defaults) {
    const int choice=g3PerformanceDiagnosticsChoice(defaults);
    return choice<0 ? g3_mobile_env_flag("G3_METAL_STATS") : choice!=0;
}

static inline UIAction *g3PerformanceDiagnosticsAction(NSUserDefaults *defaults,void (^refresh)(void)) {
    UIAction *entry=[UIAction actionWithTitle:@"性能诊断" image:nil identifier:@"gow3.performance-diagnostics"
                                    handler:^(__kindof UIAction *action) {
        (void)action;
        [defaults setBool:!g3PerformanceDiagnosticsOn(defaults) forKey:G3PerformanceDiagnosticsKey];
        if (refresh) refresh();
    }];
    entry.subtitle=@"开始游戏时生效，记录到 log.txt";
    entry.state=g3PerformanceDiagnosticsOn(defaults) ? UIMenuElementStateOn : UIMenuElementStateOff;
    return entry;
}

static NSString *const G3AudioDiagnosticsKey=@"G3PrePlayAudioDiagnostics";

static inline int g3AudioDiagnosticsChoice(NSUserDefaults *defaults) {
    id value=[defaults objectForKey:G3AudioDiagnosticsKey];
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)==CFBooleanGetTypeID() ? [value boolValue] : -1;
}

static inline bool g3AudioDiagnosticsOn(NSUserDefaults *defaults) {
    int choice=g3AudioDiagnosticsChoice(defaults);
    return choice<0 ? g3_mobile_env_flag("GOW3_AUDIO_STATS") : choice!=0;
}
static inline UIAction *g3AudioDiagnosticsAction(NSUserDefaults *defaults,void (^refresh)(void)) {
    UIAction *entry=[UIAction actionWithTitle:@"掉音诊断" image:nil identifier:@"gow3.audio-diagnostics"
                                    handler:^(__kindof UIAction *action) {
        (void)action;
        [defaults setBool:!g3AudioDiagnosticsOn(defaults) forKey:G3AudioDiagnosticsKey];
        if (refresh) refresh();
    }];
    entry.subtitle=@"下次开始游戏时生效；只记录音频队列，不改变声音";
    entry.state=g3AudioDiagnosticsOn(defaults) ? UIMenuElementStateOn : UIMenuElementStateOff;
    return entry;
}

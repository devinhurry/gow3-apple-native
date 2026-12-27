// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>

// ShowGameFPS is also the master switch in the iOS Settings bundle.
typedef NS_ENUM(NSInteger, G3OverlayMode) { G3OverlayOff, G3OverlayFPS, G3OverlayPerformance };
static NSString *const G3FPSOnlyKey=@"G3FPSOnly";
static NSString *const G3MetalHUDKey=@"G3MetalHUD";
static inline G3OverlayMode g3OverlayMode(NSUserDefaults *defaults) {
    if (![defaults boolForKey:@"ShowGameFPS"]) return G3OverlayOff;
    return [defaults boolForKey:G3FPSOnlyKey] ? G3OverlayFPS : G3OverlayPerformance;
}
static inline void g3SelectOverlay(NSUserDefaults *defaults,G3OverlayMode mode) {
    if (mode!=G3OverlayOff) [defaults setBool:mode==G3OverlayFPS forKey:G3FPSOnlyKey];
    [defaults setBool:mode!=G3OverlayOff forKey:@"ShowGameFPS"];
}

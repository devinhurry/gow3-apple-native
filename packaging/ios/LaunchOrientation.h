#pragma once
#import <UIKit/UIKit.h>

// The normal Play mask is never narrowed. Only a new compact iPhone scene
// receives a one-time geometry preference; modal, foreground and play
// transitions keep the orientation the user already selected.
static inline BOOL g3PrefersLaunchLandscape(UIWindowScene *scene) {
    UITraitCollection *traits = scene.traitCollection;
    return traits.userInterfaceIdiom == UIUserInterfaceIdiomPhone &&
        !(traits.horizontalSizeClass == UIUserInterfaceSizeClassRegular &&
          traits.verticalSizeClass == UIUserInterfaceSizeClassRegular);
}

static inline UIInterfaceOrientationMask g3NormalPhoneOrientations(void) {
    return UIInterfaceOrientationMaskPortrait | UIInterfaceOrientationMaskLandscape;
}

static inline BOOL g3CanRequestLaunchLandscape(UIWindowScene *scene) {
    UIWindowSceneGeometry *geometry = scene.effectiveGeometry;
    return geometry && g3PrefersLaunchLandscape(scene) &&
        !geometry.isInterfaceOrientationLocked &&
        !UIInterfaceOrientationIsLandscape(geometry.interfaceOrientation);
}

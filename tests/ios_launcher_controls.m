// SPDX-License-Identifier: GPL-2.0-or-later
// With an iOS simulator booted, from the repository root:
// xcrun -sdk iphonesimulator clang -target arm64-apple-ios26.0-simulator -fobjc-arc -fblocks tests/ios_launcher_controls.m -framework UIKit -framework Foundation -framework QuartzCore -framework CoreGraphics -framework MetalKit -o /tmp/g3-controls-test
// xcrun simctl spawn booted /tmp/g3-controls-test
#import "../packaging/ios/Launcher.h"
#include <assert.h>

static unsigned strength;
void g3_pad_set_vibration_percent(unsigned percent) { strength=percent; }

static G3Launcher *openControls(CGRect frame) {
    G3Launcher *launcher=[[G3Launcher alloc] initWithFrame:frame];
    [launcher openSettings];
    UIButton *tab=[launcher valueForKey:@"input"];
    [tab sendActionsForControlEvents:UIControlEventTouchUpInside];
    [launcher setNeedsLayout];
    [launcher layoutIfNeeded];
    assert(tab.selected && ![[launcher valueForKey:@"controls"] isHidden]);
    return launcher;
}

int main(void) { @autoreleasepool {
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    [prefs removeObjectForKey:G3RumbleEnabledKey];
    [prefs removeObjectForKey:G3RumbleStrengthKey];
    [prefs setInteger:540 forKey:@"G3ScenePreset"];
    G3Launcher *launcher=openControls(CGRectMake(0,0,320,568));
    UISwitch *toggle=[launcher valueForKeyPath:@"controls.rumble"];
    UISlider *slider=[launcher valueForKeyPath:@"controls.slider"];
    assert(toggle.on && slider.enabled && slider.value==100 && strength==100);
    assert(CGRectContainsRect(slider.superview.bounds,slider.frame));
    slider.value=37;
    [slider sendActionsForControlEvents:UIControlEventValueChanged];
    assert(strength==37 && [slider.accessibilityValue isEqual:@"37%"]);
    toggle.on=NO;
    [toggle sendActionsForControlEvents:UIControlEventValueChanged];
    assert(!slider.enabled && strength==0);

    launcher=openControls(CGRectMake(0,0,844,390));
    toggle=[launcher valueForKeyPath:@"controls.rumble"];
    slider=[launcher valueForKeyPath:@"controls.slider"];
    assert(!toggle.on && !slider.enabled && slider.value==37 && strength==0);
    toggle.on=YES;
    [toggle sendActionsForControlEvents:UIControlEventValueChanged];
    assert(slider.enabled && strength==37);
    slider.value=0;
    [slider sendActionsForControlEvents:UIControlEventValueChanged];
    assert(strength==0);
    launcher=openControls(CGRectMake(0,0,390,844));
    toggle=[launcher valueForKeyPath:@"controls.rumble"];
    slider=[launcher valueForKeyPath:@"controls.slider"];
    assert(toggle.on && slider.value==0 && strength==0);
    toggle.on=NO;
    [toggle sendActionsForControlEvents:UIControlEventValueChanged];
    [launcher reset];
    assert(toggle.on && slider.enabled && slider.value==100 && strength==100);
    assert([prefs integerForKey:@"G3ScenePreset"]==540);
    [prefs removeObjectForKey:@"G3ScenePreset"];
    return 0;
} }

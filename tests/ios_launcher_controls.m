// SPDX-License-Identifier: GPL-2.0-or-later
// With an iOS simulator booted, from the repository root:
// xcrun -sdk iphonesimulator clang -target arm64-apple-ios26.0-simulator -fobjc-arc -fblocks tests/ios_launcher_controls.m -framework UIKit -framework Foundation -framework QuartzCore -framework CoreGraphics -framework MetalKit -o /tmp/g3-controls-test
// xcrun simctl spawn booted /tmp/g3-controls-test
#import "../packaging/ios/Launcher.h"
#include <assert.h>

static unsigned strength;
void g3_pad_set_vibration_percent(unsigned percent) { strength=percent; }

// simctl spawn does not create a UIApplication to route target/action events.
// Invoke the actual registered selector, including the sender for showTab:.
static void fire(UIControl *control, UIControlEvents event) {
    assert(control.allTargets.count==1);
    id target=control.allTargets.anyObject;
    NSArray *actions=[control actionsForTarget:target forControlEvent:event];
    assert(actions.count==1);
    SEL selector=NSSelectorFromString(actions.firstObject);
    NSMethodSignature *signature=[target methodSignatureForSelector:selector];
    NSInvocation *call=[NSInvocation invocationWithMethodSignature:signature];
    call.selector=selector;
    if (signature.numberOfArguments==3) [call setArgument:&control atIndex:2];
    [call invokeWithTarget:target];
}

static G3Launcher *openControls(CGRect frame) {
    G3Launcher *launcher=[[G3Launcher alloc] initWithFrame:frame];
    [launcher openSettings];
    UIButton *tab=[launcher valueForKey:@"input"];
    fire(tab,UIControlEventTouchUpInside);
    // A standalone view has no window providing a safe area.
    [launcher layoutSettings:frame unit:MIN(7,MIN(frame.size.height/100,frame.size.width/120))];
    UIView *controls=[launcher valueForKey:@"controls"];
    [controls setNeedsLayout];
    [controls layoutIfNeeded];
    assert(!CGRectIsEmpty(controls.bounds));
    assert(tab.selected && ![[launcher valueForKey:@"controls"] isHidden]);
    return launcher;
}

int main(void) { @autoreleasepool {
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    [prefs removeObjectForKey:@"G3QuickOpacity"];
    [prefs removeObjectForKey:G3RumbleEnabledKey];
    [prefs removeObjectForKey:G3RumbleStrengthKey];
    [prefs setInteger:540 forKey:@"G3ScenePreset"];
    G3Launcher *launcher=openControls(CGRectMake(0,0,320,568));
    UISwitch *toggle=[launcher valueForKeyPath:@"controls.rumble"];
    UISlider *slider=[launcher valueForKeyPath:@"controls.slider"];
    assert(toggle.on && slider.enabled && slider.value==100 && strength==100);
    assert(CGRectContainsRect(slider.superview.bounds,slider.frame));
    UISlider *opacity=[launcher valueForKeyPath:@"controls.opacity"];
    assert(opacity.value==.75 && CGRectContainsRect(opacity.superview.bounds,opacity.frame));
    assert(!CGRectIntersectsRect(opacity.frame,slider.frame));
    opacity.value=.5;
    fire(opacity,UIControlEventValueChanged);
    assert([prefs floatForKey:@"G3QuickOpacity"]==.5);
    slider.value=37;
    fire(slider,UIControlEventValueChanged);
    assert(strength==37 && [slider.accessibilityValue isEqual:@"37%"]);
    toggle.on=NO;
    fire(toggle,UIControlEventValueChanged);
    assert(!slider.enabled && strength==0);

    launcher=openControls(CGRectMake(0,0,844,390));
    toggle=[launcher valueForKeyPath:@"controls.rumble"];
    slider=[launcher valueForKeyPath:@"controls.slider"];
    assert(!toggle.on && !slider.enabled && slider.value==37 && strength==0);
    toggle.on=YES;
    fire(toggle,UIControlEventValueChanged);
    assert(slider.enabled && strength==37);
    slider.value=0;
    fire(slider,UIControlEventValueChanged);
    assert(strength==0);
    launcher=openControls(CGRectMake(0,0,390,844));
    toggle=[launcher valueForKeyPath:@"controls.rumble"];
    slider=[launcher valueForKeyPath:@"controls.slider"];
    assert(toggle.on && slider.value==0 && strength==0);
    toggle.on=NO;
    fire(toggle,UIControlEventValueChanged);
    [launcher reset];
    assert(toggle.on && slider.enabled && slider.value==100 && strength==100);
    assert([prefs integerForKey:@"G3ScenePreset"]==540);
    assert([prefs floatForKey:@"G3QuickOpacity"]==.75);
    __block BOOL resumed=NO;
    launcher.returnToGame=^{ resumed=YES; };
    [launcher openSettings];
    [launcher goBack];
    assert(resumed && !launcher.returnToGame);
    [prefs removeObjectForKey:@"G3ScenePreset"];
    return 0;
} }

// SPDX-License-Identifier: GPL-2.0-or-later
// With an iOS simulator booted, from the repository root:
// xcrun -sdk iphonesimulator clang -target arm64-apple-ios26.0-simulator -fobjc-arc -fblocks tests/ios_touch_editor.m -framework UIKit -framework CoreGraphics -framework QuartzCore -framework Foundation -framework GameController -o /tmp/g3-pad-test
// xcrun simctl spawn booted /tmp/g3-pad-test
#import "../packaging/ios/QuickMenu.h"
#import "../packaging/ios/TouchPad.m"
#import "../packaging/ios/FPSHUD.h"
#include <assert.h>

static uint32_t buttons;
static unsigned inputs;
void g3_queue_pad_tap(uint32_t mask) { assert(mask==BTN_CROSS); }
void g3_clear_pad_taps(uint32_t mask) {}
void g3_queue_pad_swipe(uint8_t x,uint8_t y) { assert(0 && "unexpected swipe"); }
void g3_clear_pad_swipe(void) {}
void g3_set_pad(uint32_t mask,uint8_t lx,uint8_t ly,uint8_t rx,uint8_t ry) {
    buttons=mask;
    if (mask || lx!=128 || ly!=128 || rx!=128 || ry!=128) inputs++;
}

@interface TestFinger : UITouch
@property(nonatomic) CGPoint point;
@end
@implementation TestFinger
- (CGPoint)locationInView:(UIView *)view { return self.point; }
@end

@interface TestDrag : UIPanGestureRecognizer
@property(nonatomic) UIGestureRecognizerState phase;
@property(nonatomic) CGPoint delta;
@end
@implementation TestDrag
- (UIGestureRecognizerState)state { return _phase; }
- (CGPoint)translationInView:(UIView *)view { return _delta; }
@end

static void checkOverlay(void) {
    G3PerformanceHUDView *view=[G3PerformanceHUDView new];
    G3HUDFrame frame={.displayPrimary=true,.displayFPS=59.9,.originalFPS=30,.frameGen=true,
        .slowPercent=1.2,.gpu={56,15.25,3.5},
        .size=g3VideoOutSize(960,540),.drawableSize=g3VideoOutSize(1920,1080)};
    G3HUDSystemMetrics metrics={.cpu=22,.memoryGiB=1.25};
    [view setFrameSample:frame system:metrics];
    NSString *body=[view valueForKeyPath:@"metrics.text"];
    for (NSString *part in @[@"30➞60 FPS",@"1.2%",@"CPU 22%  GPU 56%",@"3.50 ms",@"GPU 15.25 ms"]) {
        assert([body containsString:part] && [view.accessibilityLabel containsString:part]);
    }
    NSArray<NSString *> *lines=[body componentsSeparatedByString:@"\n"];
    assert(lines.count==8 && [lines[1] isEqual:@"30➞60 FPS"] && [lines[2] hasSuffix:@"1.2%"]);
    assert([lines[3] isEqual:@"540p➞1080p"] && [lines[6] hasSuffix:@"3.50 ms"]);
    G3HUDFrame partial=frame;
    partial.drawableSize=0;
    assert([g3HUDResolutionText(partial) isEqual:@"--"]);
    partial.originalFPS=29.6;
    partial.displayFPS=59.2;
    assert([g3HUDFPSText(partial) isEqual:@"30➞60 FPS"]);
    view.fpsOnly=YES;
    [view setFrameSample:frame system:metrics];
    assert([[view valueForKeyPath:@"metrics.text"] isEqual:@"30➞60"]);
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    [prefs registerDefaults:@{@"ShowGameFPS":@YES}];
    for (NSString *key in @[@"ShowGameFPS",G3FPSOnlyKey,G3MetalHUDKey]) [prefs removeObjectForKey:key];
    assert(g3OverlayMode(prefs)==G3OverlayPerformance);
    [prefs setBool:YES forKey:G3MetalHUDKey];
    g3SelectOverlay(prefs,G3OverlayFPS);
    assert([prefs boolForKey:@"ShowGameFPS"] && g3OverlayMode(prefs)==G3OverlayFPS);
    g3SelectOverlay(prefs,G3OverlayOff);
    assert(![prefs boolForKey:@"ShowGameFPS"] && [prefs boolForKey:G3MetalHUDKey]);
    [prefs setBool:YES forKey:@"ShowGameFPS"];
    assert(g3OverlayMode(prefs)==G3OverlayFPS);
    G3FPSHUD *hud=[[G3FPSHUD alloc] initWithSample:^G3HUDFrame {
        return (G3HUDFrame){.displayPrimary=true,.displayFPS=42.8};
    }];
    [hud setFPSOnly:YES];
    [hud setVisible:YES];
    assert(!hud.label.hidden && [hud.label.accessibilityLabel isEqual:@"43 FPS"]);
    assert([[hud.label valueForKeyPath:@"metrics.text"] isEqual:@"43"]);
    assert(![hud valueForKey:@"system"]);
    [hud setFPSOnly:NO];
    assert([hud valueForKey:@"system"]);
    [hud setVisible:NO];
    assert(hud.label.hidden && ![hud valueForKey:@"system"]);
    g3SelectOverlay(prefs,G3OverlayPerformance);
    assert(g3OverlayMode(prefs)==G3OverlayPerformance);
    [prefs removeObjectForKey:G3MetalHUDKey];
}
static void checkGear(G3TouchPad *pad) {
    UIViewController *owner=[UIViewController new];
    owner.view.frame=CGRectMake(0,0,800,360);
    G3QuickMenu *gear=[[G3QuickMenu alloc] initWithOwner:owner pad:pad];
    TestDrag *drag=[TestDrag new];
    drag.phase=UIGestureRecognizerStateBegan;
    [gear drag:drag];
    drag.delta=CGPointMake(-1000,1000);
    drag.phase=UIGestureRecognizerStateEnded;
    [gear drag:drag];
    assert(CGPointEqualToPoint(gear.center,CGPointMake(22,338)));
    owner.view.frame=CGRectMake(0,0,390,800);
    gear=[[G3QuickMenu alloc] initWithOwner:owner pad:pad];
    assert(CGPointEqualToPoint(gear.center,CGPointMake(22,778)));
    pad.hidden=YES;
    [gear place];
    assert(gear.hidden);
    pad.hidden=NO;
}

int main(void) { @autoreleasepool {
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    for (NSString *key in @[layoutKey,@"G3PadHidden",@"G3QuickPosition",@"G3QuickHidden"])
        [prefs removeObjectForKey:key];
    CGRect landscape=CGRectMake(0,0,800,360);
    G3TouchPad *pad=[[G3TouchPad alloc] initWithFrame:landscape];
    [pad setNeedsLayout]; [pad layoutIfNeeded];
    CGRect full=[pad performanceHUDFrameWithWidth:134 height:136];
    assert(CGRectGetMinX(full)>145*1.125 && CGRectGetMaxX(full)<400-48*1.125);
    checkGear(pad);
    checkOverlay();
    CGPoint cross=CGPointMake(800-97*1.125,360-47*1.125);
    assert([pad buttonAt:cross]==BTN_CROSS);
    [pad editLayoutWithCompletion:^{}];
    G3PadEditor *editor=[pad valueForKey:@"editor"];
    TestFinger *finger=[TestFinger new];
    finger.point=cross;
    NSSet *touches=[NSSet setWithObject:finger];
    [pad touchesBegan:touches withEvent:nil];
    finger.point=CGPointMake(600,300);
    [pad touchesMoved:touches withEvent:nil];
    [pad touchesEnded:touches withEvent:nil];
    assert(!inputs && [pad buttonAt:finger.point]==BTN_CROSS && [pad buttonAt:cross]!=BTN_CROSS);
    CGPoint edge=CGPointMake(557,300);
    editor.change(@"size",@1.45);
    assert([pad buttonAt:edge]!=BTN_CROSS);
    editor.change(@"hit",@1.45);
    assert([pad buttonAt:edge]==BTN_CROSS);
    editor.change(@"hidden",@YES);
    assert([pad buttonAt:finger.point]!=BTN_CROSS);
    editor.change(@"hidden",@NO);
    pad.frame=CGRectMake(0,0,390,800);
    [pad layoutIfNeeded];
    [pad selectControl:4];
    editor.change(@"opacity",@.75);
    pad.frame=landscape;
    [pad layoutIfNeeded];
    assert([pad buttonAt:finger.point]==BTN_CROSS);
    editor.finish(YES);
    NSDictionary *stored=[prefs dictionaryForKey:layoutKey];
    assert([stored[@"portrait"][controlID((Key){.button=BTN_TRIANGLE},4)][@"opacity"] doubleValue]==.75);
    [pad touchesBegan:touches withEvent:nil];
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.06]];
    assert(buttons==BTN_CROSS);
    [pad touchesEnded:touches withEvent:nil];
    assert(!buttons);
    pad=[[G3TouchPad alloc] initWithFrame:landscape];
    [pad setNeedsLayout]; [pad layoutIfNeeded];
    assert([pad buttonAt:finger.point]==BTN_CROSS);
    [pad editLayoutWithCompletion:^{}];
    editor=[pad valueForKey:@"editor"];
    editor.restore(NO);
    assert([pad buttonAt:cross]==BTN_CROSS);
    editor.finish(NO);
    assert([pad buttonAt:finger.point]==BTN_CROSS);
    [pad editLayoutWithCompletion:^{}];
    editor=[pad valueForKey:@"editor"];
    editor.restore(YES);
    editor.finish(YES);
    assert([pad buttonAt:cross]==BTN_CROSS);
    assert([[prefs dictionaryForKey:layoutKey][@"portrait"] isEqual:stored[@"portrait"]]);
    pad.controlsHidden=YES;
    finger.point=cross;
    [pad touchesBegan:touches withEvent:nil];
    assert(!buttons);
    puts("Touch layout and quick menu tests passed");
    return 0;
} }

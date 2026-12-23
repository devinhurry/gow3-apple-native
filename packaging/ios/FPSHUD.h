// SPDX-License-Identifier: GPL-2.0-or-later
// One native overlay implementation shared by the two interactive hosts.
#pragma once
#import <TargetConditionals.h>
#import <QuartzCore/QuartzCore.h>
#import "GameFPS.h"
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
@interface G3FPSLabel : NSTextField @end
@implementation G3FPSLabel
- (NSView *)hitTest:(NSPoint)point { return nil; }
- (BOOL)acceptsFirstResponder { return NO; }
@end
#else
#import <UIKit/UIKit.h>
#endif

@interface G3FPSHUD : NSObject
#if TARGET_OS_OSX
@property(nonatomic,readonly) G3FPSLabel *label;
- (BOOL)consumeKeyDown:(NSEvent *)event;
#else
@property(nonatomic,readonly) UILabel *label;
#endif
- (instancetype)initWithCounter:(uint64_t (^)(void))counter;
- (void)setVisible:(BOOL)visible;
@end

@implementation G3FPSHUD {
    uint64_t (^_counter)(void);
    NSTimer *_timer;
    G3FPSSample _previous;
}
- (instancetype)initWithCounter:(uint64_t (^)(void))counter {
    if (!(self=[super init])) return nil;
    _counter=[counter copy];
#if TARGET_OS_OSX
    _label=[[G3FPSLabel alloc] initWithFrame:NSZeroRect];
    _label.editable=NO;
    _label.selectable=NO;
    _label.bordered=NO;
    _label.drawsBackground=NO;
    _label.wantsLayer=YES;
    _label.alignment=NSTextAlignmentCenter;
    _label.textColor=NSColor.whiteColor;
    _label.font=[NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightSemibold];
    _label.layer.backgroundColor=[NSColor colorWithWhite:0 alpha:0.65].CGColor;
#else
    _label=[UILabel new];
    _label.textAlignment=NSTextAlignmentCenter;
    _label.userInteractionEnabled=NO;
    _label.textColor=UIColor.whiteColor;
    _label.backgroundColor=[UIColor colorWithWhite:0 alpha:0.65];
    _label.font=[UIFont monospacedDigitSystemFontOfSize:12 weight:UIFontWeightSemibold];
#endif
    _label.layer.cornerRadius=5;
    _label.layer.masksToBounds=YES;
    _label.hidden=YES;
    return self;
}
#if TARGET_OS_OSX
- (BOOL)consumeKeyDown:(NSEvent *)event {
    if (event.keyCode!=kVK_ANSI_F || (event.modifierFlags & (NSEventModifierFlagCommand |
        NSEventModifierFlagControl | NSEventModifierFlagOption))) return NO;
    if (!event.isARepeat) [self setVisible:self.label.hidden];
    return YES;
}
#endif
- (void)setText:(NSString *)text {
#if TARGET_OS_OSX
    _label.stringValue=text;
#else
    _label.text=text;
#endif
}
- (void)setVisible:(BOOL)visible {
    if (visible==(_timer!=nil)) return;
    [_timer invalidate]; _timer=nil;
    _label.hidden=!visible;
    if (!visible) return;
    [self setText:@"绘制 — FPS"];
    _previous=(G3FPSSample){_counter(),CACurrentMediaTime()};
    __weak G3FPSHUD *weakSelf=self;
    _timer=[NSTimer timerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
        G3FPSHUD *hud=weakSelf;
        if (!hud) { [timer invalidate]; return; }
        double rate=g3GameFPS(&hud->_previous,hud->_counter(),CACurrentMediaTime());
        [hud setText:rate>=0 ? [NSString stringWithFormat:@"绘制 %.1f FPS",rate] : @"绘制 — FPS"];
    }];
    _timer.tolerance=0.08;
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}
- (void)dealloc { [_timer invalidate]; }
@end

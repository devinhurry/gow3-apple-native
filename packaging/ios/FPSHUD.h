// SPDX-License-Identifier: GPL-2.0-or-later
// One native overlay implementation shared by the two interactive hosts.
#pragma once
#import <TargetConditionals.h>
#import <QuartzCore/QuartzCore.h>
#import "GameFPS.h"

enum { G3FPSHUDWidth=156, G3FPSHUDCappedWidth=244, G3FPSHUDHeight=20 };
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
- (instancetype)initWithSample:(G3HUDFrame (^)(void))sample;
- (void)setVisible:(BOOL)visible;
@end

@implementation G3FPSHUD {
    G3HUDFrame (^_sample)(void);
    NSTimer *_timer;
    G3FPSSample _previous;
}
- (instancetype)initWithSample:(G3HUDFrame (^)(void))sample {
    if (!(self=[super init])) return nil;
    _sample=[sample copy];
#if TARGET_OS_OSX
    _label=[[G3FPSLabel alloc] initWithFrame:NSZeroRect];
    _label.editable=NO;
    _label.selectable=NO;
    _label.usesSingleLineMode=YES;
    _label.lineBreakMode=NSLineBreakByTruncatingTail;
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
    _label.adjustsFontSizeToFitWidth=YES;
    _label.minimumScaleFactor=0.76;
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
- (void)setRate:(double)rate frame:(G3HUDFrame)frame {
    uint64_t size=frame.size;
    NSString *fps=rate>=0 ? [NSString stringWithFormat:@"%.1f FPS",rate] : @"-- FPS";
    NSString *dimensions=size ? [NSString stringWithFormat:@"%u×%u",(unsigned)(size>>32),(unsigned)size] : @"--";
    NSString *text=[NSString stringWithFormat:@"%@ · %@",fps,dimensions];
#if TARGET_OS_OSX
    _label.stringValue=text;
#else
    if(frame.displayPrimary) {
        NSString *display=frame.displayFPS>=0 ? [NSString stringWithFormat:@"%.1f",frame.displayFPS] : @"--";
        NSString *render=rate>=0 ? [NSString stringWithFormat:@"%.1f",rate] : @"--";
        text=[NSString stringWithFormat:@"显示 %@ · 渲染 %@ FPS · %@",display,render,dimensions];
        _label.accessibilityLabel=[NSString stringWithFormat:@"显示帧率 %@，游戏渲染帧率 %@，内部渲染分辨率 %@",display,render,dimensions];
    } else _label.accessibilityLabel=nil;
    _label.text=text;
#endif
}
- (void)setVisible:(BOOL)visible {
    if (visible==(_timer!=nil)) return;
    [_timer invalidate]; _timer=nil;
    _label.hidden=!visible;
    if (!visible) return;
    G3HUDFrame starting=_sample();
    [self setRate:-1 frame:starting];
    _previous=(G3FPSSample){starting.count,CACurrentMediaTime()};
    __weak G3FPSHUD *weakSelf=self;
    _timer=[NSTimer timerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
        G3FPSHUD *hud=weakSelf;
        if (!hud) { [timer invalidate]; return; }
        G3HUDFrame frame=hud->_sample();
        double rate=g3GameFPS(&hud->_previous,frame.count,CACurrentMediaTime());
        [hud setRate:rate frame:frame];
    }];
    _timer.tolerance=0.08;
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}
- (void)dealloc { [_timer invalidate]; }
@end

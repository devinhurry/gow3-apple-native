// SPDX-License-Identifier: GPL-2.0-or-later
// Headless AppKit smoke test: no window, game, Metal device or image input.
#import "../packaging/ios/FPSHUD.h"
#include <assert.h>

static void tick(void) {
    NSDate *end=[NSDate dateWithTimeIntervalSinceNow:1.22];
    while (end.timeIntervalSinceNow>0)
        [NSRunLoop.currentRunLoop runUntilDate:end];
}

static NSEvent *key(unsigned short code,BOOL repeat) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0
        timestamp:0 windowNumber:0 context:nil characters:@"" charactersIgnoringModifiers:@""
        isARepeat:repeat keyCode:code];
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        __block uint64_t count=70;
        G3FPSHUD *hud=[[G3FPSHUD alloc] initWithCounter:^uint64_t{ return count; }];
        assert(hud.label.hidden);
        assert([hud.label isKindOfClass:G3FPSLabel.class] && !hud.label.acceptsFirstResponder);
        assert([hud.label hitTest:NSMakePoint(0,0)]==nil);
        [hud setVisible:YES];
        assert(!hud.label.hidden && [hud.label.stringValue isEqual:@"绘制 — FPS"]);
        count+=30;
        tick();
        double value=[[hud.label.stringValue componentsSeparatedByString:@" "][1] doubleValue];
        assert(value>0 && value<=31);
        tick();
        assert([hud.label.stringValue isEqual:@"绘制 0.0 FPS"]);
        assert(![hud consumeKeyDown:key(kVK_ANSI_W,NO)] && !hud.label.hidden);
        assert([hud consumeKeyDown:key(kVK_ANSI_F,NO)] && hud.label.hidden);
        assert([hud consumeKeyDown:key(kVK_ANSI_F,YES)] && hud.label.hidden);
        count+=1000;
        assert([hud consumeKeyDown:key(kVK_ANSI_F,NO)] && !hud.label.hidden);
        assert([hud.label.stringValue isEqual:@"绘制 — FPS"]);
        tick();
        assert([hud.label.stringValue isEqual:@"绘制 0.0 FPS"]);
        [hud setVisible:NO];
    }
    return 0;
}

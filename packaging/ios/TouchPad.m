// SPDX-License-Identifier: GPL-2.0-or-later
#import "TouchPad.h"
#include "TouchStick.h"
#include "StickDrawing.h"
#import <GameController/GameController.h>
#include "../../src/runtime_pad_types.h"
extern void g3_queue_pad_tap(uint32_t);
extern void g3_clear_pad_taps(void);
extern void g3_set_pad(uint32_t, uint8_t, uint8_t, uint8_t, uint8_t);

typedef struct {
    CGPoint center;
    CGFloat radius;
    uint32_t button;
    __unsafe_unretained NSString *title;
} Key;

@implementation G3TouchPad {
    Key keys[20];
    NSUInteger count;
    NSMutableSet<UITouch *> *contacts;
    __weak UITouch *sticks[2];
    CGPoint axes[2];
    G3StickPoint anchors[2];
    CGFloat landscapeScale;
    CGFloat stickRadii[2];
    NSMutableSet<UITouch *> *landscapeTouches;
    __weak UITouch *tapCandidate;
    int tapSide, lastTapSide;
    CGPoint tapOrigin, lastTapPoint;
    NSTimeInterval tapStarted, lastTapEnded;
    UIImpactFeedbackGenerator *feedback;
    BOOL landscape;
    CGRect layoutFrame;
    UIInterfaceOrientation layoutOrientation;
    uint32_t pressed;
    BOOL compact;
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self=[super initWithFrame:frame])) {
        self.multipleTouchEnabled=YES;
        self.opaque=NO;
        self.contentMode=UIViewContentModeRedraw;
        contacts=[NSMutableSet set];
        landscapeTouches=[NSMutableSet set];
        feedback=[[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
        NSNotificationCenter *center=NSNotificationCenter.defaultCenter;
        [center addObserver:self selector:@selector(controllerChanged:) name:@"G3PhysicalPadActive" object:nil];
        [center addObserver:self selector:@selector(physicalStickActive:) name:@"G3PhysicalStickActive" object:nil];
        [center addObserver:self selector:@selector(controllerChanged:) name:GCControllerDidDisconnectNotification object:nil];
        [self reset];
    }
    return self;
}

- (void)controllerChanged:(NSNotification *)notice {
    // A keyboard or Simulator can advertise a controller with no gamepad in use.
    compact=[notice.name isEqualToString:@"G3PhysicalPadActive"];
    [self reset];
}

- (void)physicalStickActive:(NSNotification *)notice {
    if (landscape) {
        compact=YES;
        [self reset];
    }
}

- (void)setHidden:(BOOL)hidden {
    if (landscape && hidden && !self.hidden) [self reset];
    [super setHidden:hidden];
}

- (void)reset {
    [contacts removeAllObjects];
    [landscapeTouches removeAllObjects];
    tapCandidate=nil;
    lastTapEnded=0;
    g3_clear_pad_taps();
    sticks[0]=sticks[1]=nil;
    axes[0]=axes[1]=CGPointZero;
    pressed=0;
    g3_set_pad(0,128,128,128,128);
    [self setNeedsDisplay];
}

static CGFloat padScale(CGFloat width,CGFloat height,BOOL portrait) {
    CGFloat area=portrait ? MIN(height*0.52,350) : height;
    return MIN(1.24, MIN(area/320,width/(portrait ? 370 : 645)));
}

- (CGRect)performanceHUDFrameWithWidth:(CGFloat)width height:(CGFloat)height {
    CGRect safe=self.frame;
    CGFloat w=safe.size.width, h=safe.size.height;
    if (w<=16 || h<height+6) return CGRectZero;
    CGFloat left=8, right=w-8, top=6;
    if (h<=w) {
        CGFloat scale=padScale(w,h,NO);
        // Space between the left shoulder pair and the centre pad keys.
        left=111*scale+6;
        right=w/2-48*scale-6;
        if (right-left<width*0.76) {
            // In a narrow landscape window the upper gap cannot fit the
            // text. Drop below the centre buttons, away from side controls.
            left=w*0.25; right=w*0.75;
            top=51*scale+6;
        }
    }
    CGFloat fitted=MIN(width,right-left);
    top=MIN(top,h-height);
    return CGRectMake(safe.origin.x+(left+right-fitted)*0.5,safe.origin.y+top,fitted,height);
}

- (void)layoutSubviews {
    [super layoutSubviews];
    UIInterfaceOrientation orientation=self.window.windowScene.effectiveGeometry.interfaceOrientation;
    BOOL geometryChanged=!CGRectEqualToRect(layoutFrame,self.frame) || layoutOrientation!=orientation;
    layoutOrientation=orientation;
    layoutFrame=self.frame;
    CGFloat w=self.bounds.size.width, h=self.bounds.size.height;
    BOOL portrait=h>w;
    landscape=!portrait;
    // Composite the entire landscape control overlay once; the game and HUD
    // are sibling views, and the portrait overlay keeps its original opacity.
    self.alpha=portrait ? 1 : .8;
    if (portrait || geometryChanged) [self reset];
    CGFloat area=portrait ? MIN(h*0.52,350) : h;
    CGFloat s=padScale(w,h,portrait);
    landscapeScale=s;
    BOOL phone=self.traitCollection.userInterfaceIdiom==UIUserInterfaceIdiomPhone;
    for (unsigned i=0;i<2;i++) stickRadii[i]=g3_touch_radius(i==G3TouchRight,phone)*s;
    CGFloat top=h-area+28*s, row=h-92*s, side=32*s;
    CGFloat x=w-97*s, y=row-8*s, gap=53*s;
    CGFloat left=88*s;
    count=0;
#define KEY(X,Y,R,M,T) keys[count++]=(Key){{(X),(Y)},(R)*s,M,@T}
    KEY(left,row,60,0,"");
    KEY(portrait ? w*0.5 : x-151*s,portrait ? h-42*s : h-65*s,portrait ? 35 : 46,0,"");
    KEY(x+gap,y,26,BTN_CIRCLE,"○");
    KEY(x-gap,y,26,BTN_SQUARE,"□");
    KEY(x,y-gap,26,BTN_TRIANGLE,"△");
    KEY(x,y+gap,26,BTN_CROSS,"×");
    KEY(side,top,23,BTN_L1,"L1");
    KEY(side+56*s,top,23,BTN_L2,"L2");
    KEY(w-side,top,23,BTN_R1,"R1");
    KEY(w-side-56*s,top,23,BTN_R2,"R2");
    KEY(w*0.5-27*s,top,21,BTN_TOUCHPAD,"▭");
    KEY(w*0.5+27*s,top,21,BTN_OPTIONS,"☰");
    KEY(left,top+45*s,19,BTN_UP,"↑");
    KEY(left,top+118*s,19,BTN_DOWN,"↓");
    KEY(left-38*s,top+81*s,19,BTN_LEFT,"←");
    KEY(left+38*s,top+81*s,19,BTN_RIGHT,"→");
    if (portrait) {
        KEY(left+86*s,top+88*s,20,BTN_L3,"L3");
        KEY(w-left-33*s,top+88*s,20,BTN_R3,"R3");
    } else {
        KEY(w*0.5,h-42*s,28,BTN_L3|BTN_R3,"L3+R3");
    }
#undef KEY
}

- (uint32_t)buttonAt:(CGPoint)p {
    CGFloat best=CGFLOAT_MAX;
    uint32_t bit=0;
    for (unsigned i=2;i<count;++i) {
        Key k=keys[i];
        CGFloat d=hypot(p.x-k.center.x,p.y-k.center.y);
        if (d<=k.radius+7 && d<best) { best=d; bit=k.button; }
    }
    return bit;
}

- (BOOL)tapPointAllowed:(CGPoint)p side:(int)side {
    if (!CGRectContainsPoint(self.bounds,p) ||
        g3_touch_lane(p.x,self.bounds.size.width,[self buttonAt:p]!=0,NO,NO)!=side) return NO;
    if (side==G3TouchRight) {
        for (unsigned i=2;i<count;++i) {
            Key k=keys[i];
            if (g3_touch_near_button(hypot(p.x-k.center.x,p.y-k.center.y),k.radius)) return NO;
        }
    }
    return YES;
}
- (void)invalidateTap {
    tapCandidate=nil;
    lastTapEnded=0;
}
- (void)emitButtonFeedback {
    [feedback impactOccurredWithIntensity:.32];
    [feedback prepare];
}
- (void)updateTapForTouches:(NSSet<UITouch *> *)touches {
    UITouch *touch=tapCandidate;
    if (!touch || ![touches containsObject:touch]) return;
    CGPoint p=[touch locationInView:self];
    CGFloat drift=hypot(p.x-tapOrigin.x,p.y-tapOrigin.y);
    CGFloat maxDrift=stickRadii[tapSide]*g3_touch_dead_fraction(tapSide==G3TouchRight);
    if (!g3_touch_short_tap(touch.timestamp-tapStarted,drift,maxDrift) ||
        ![self tapPointAllowed:p side:tapSide]) [self invalidateTap];
}
- (void)updatePad {
    if (count<2) return;
    uint8_t values[4]={128,128,128,128};
    uint32_t previousPressed=pressed;
    pressed=0;
    for (unsigned i=0;i<2;i++) {
        axes[i]=CGPointZero;
        if (!sticks[i]) continue;
        CGPoint p=[sticks[i] locationInView:self];
        if (landscape) {
            G3StickPoint out=g3_touch_stick(&anchors[i],(G3StickPoint){p.x,p.y},
                                           stickRadii[i],i==G3TouchRight);
            axes[i]=CGPointMake(out.x,out.y);
            values[i*2]=g3_touch_axis(out.x);
            values[i*2+1]=g3_touch_axis(out.y);
            continue;
        }
        CGFloat x=p.x-keys[i].center.x, y=p.y-keys[i].center.y;
        CGFloat length=MAX(hypot(x,y),keys[i].radius*0.65);
        axes[i]=CGPointMake(x/length,y/length);
        values[i*2]=lrint((axes[i].x+1)*127.5);
        values[i*2+1]=lrint((axes[i].y+1)*127.5);
    }
    for (UITouch *touch in contacts) {
        if (touch==sticks[0] || touch==sticks[1]) continue;
        pressed|=[self buttonAt:[touch locationInView:self]];
    }
    if (landscape && (pressed & ~previousPressed)) [self emitButtonFeedback];
    g3_set_pad(pressed,values[0],values[1],values[2],values[3]);
    [self setNeedsDisplay];
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    compact=NO;
    BOOL solo=landscape && landscapeTouches.count==0 && touches.count==1;
    if (landscape && !solo) [self invalidateTap];
    if (landscape) [landscapeTouches unionSet:touches];
    for (UITouch *touch in touches) {
        CGPoint p=[touch locationInView:self];
        if (landscape) {
            if (!CGRectContainsPoint(self.bounds,p)) continue;
            int lane=g3_touch_lane(p.x,self.bounds.size.width,[self buttonAt:p]!=0,
                                  sticks[0]!=nil,sticks[1]!=nil);
            if (lane==G3TouchButton) {
                [contacts addObject:touch];
                [self invalidateTap];
            }
            else if (lane==G3TouchLeft || lane==G3TouchRight) {
                sticks[lane]=touch;
                anchors[lane]=(G3StickPoint){p.x,p.y};
                if (solo && [self tapPointAllowed:p side:lane]) {
                    if (lastTapEnded && (lastTapSide!=lane ||
                        !g3_touch_double(touch.timestamp-lastTapEnded,
                                         hypot(p.x-lastTapPoint.x,p.y-lastTapPoint.y),landscapeScale)))
                        [self invalidateTap];
                    tapCandidate=touch;
                    tapStarted=touch.timestamp;
                    tapOrigin=p;
                    tapSide=lane;
                } else [self invalidateTap];
            }
            continue;
        }
        [contacts addObject:touch];
        for (unsigned i=0;i<2;i++) {
            Key k=keys[i];
            if (!sticks[i] && hypot(p.x-k.center.x,p.y-k.center.y)<=k.radius+5) {
                sticks[i]=touch;
                break;
            }
        }
    }
    [self updatePad];
}
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (landscape) [self updateTapForTouches:touches];
    [self updatePad];
}
- (void)finishTouches:(NSSet<UITouch *> *)touches cancelled:(BOOL)cancelled {
    if (landscape) {
        if (cancelled) [self invalidateTap];
        else [self updateTapForTouches:touches];
        UITouch *touch=tapCandidate;
        if (touch && [touches containsObject:touch]) {
            if (lastTapEnded) {
                g3_queue_pad_tap(tapSide==G3TouchLeft ? BTN_L3 : BTN_R3);
                [self emitButtonFeedback];
                lastTapEnded=0;
            } else {
                lastTapEnded=touch.timestamp;
                lastTapSide=tapSide;
                lastTapPoint=tapOrigin;
            }
            tapCandidate=nil;
        }
        [landscapeTouches minusSet:touches];
    }
    for (unsigned i=0;i<2;i++) if (sticks[i] && [touches containsObject:sticks[i]]) sticks[i]=nil;
    [contacts minusSet:touches];
    [self updatePad];
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self finishTouches:touches cancelled:NO];
}
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self finishTouches:touches cancelled:YES];
}

- (void)drawRect:(CGRect)rect {
    if (compact) return;
    if (landscape && count>=2) {
        // TouchNX BOTW main 390c2b35: DmGamepad.m / botw_touch_layout.h.
        // Default BOTW layout unit is 1 and movement size is 123.2/154.
        // Keep GOW3's home position and input geometry; this is appearance only.
        const CGFloat radius=61.6, unit=.8, lineWidth=1.8;
        UITouch *left=sticks[0];
        CGPoint home=keys[0].center;
        CGPoint h=left ? CGPointMake(anchors[0].x,anchors[0].y) : home;
        if (left) {
            UIBezierPath *ring=[UIBezierPath bezierPathWithOvalInRect:CGRectMake(h.x-radius,h.y-radius,2*radius,2*radius)];
            [[UIColor colorWithWhite:.78 alpha:.10] setStroke];
            ring.lineWidth=lineWidth;
            [ring stroke];
        }
        CGFloat k=30*unit;
        UIColor *faint=[UIColor colorWithWhite:1 alpha:.15];
        UIBezierPath *knob=[UIBezierPath bezierPathWithOvalInRect:CGRectMake(h.x-k,h.y-k,2*k,2*k)];
        [faint setStroke];
        knob.lineWidth=1.5;
        [knob stroke];
        CGPathRef arrows=dm_pad_four_arrows_path(h,17*unit,12*unit);
        [faint setFill];
        [[UIBezierPath bezierPathWithCGPath:arrows] fill];
        CGPathRelease(arrows);
        if (left) {
            CGPathRef direction=dm_pad_stick_direction_path(h,[left locationInView:self],radius,unit,lineWidth);
            if (direction) {
                [[UIColor colorWithRed:226/255.0 green:222/255.0 blue:211/255.0 alpha:.15] setFill];
                [[UIBezierPath bezierPathWithCGPath:direction] fill];
                CGPathRelease(direction);
            }
        }
    }
    for (unsigned i=landscape ? 2 : 0;i<count;i++) {
        Key k=keys[i];
        CGPoint p=k.center;
        CGFloat r=k.radius;
        UIBezierPath *circle=[UIBezierPath bezierPathWithOvalInRect:CGRectMake(p.x-r,p.y-r,r*2,r*2)];
        BOOL down=k.button && (pressed & k.button)==k.button;
        [(down ? [UIColor colorWithRed:0.80 green:0.32 blue:0.13 alpha:0.8] :
                   [UIColor colorWithWhite:0.02 alpha:0.32]) setFill];
        [circle fill];
        [[UIColor colorWithWhite:1 alpha:0.55] setStroke];
        circle.lineWidth=1.2;
        [circle stroke];
        if (i<2) {
            CGFloat x=p.x+r*axes[i].x*0.55, y=p.y+r*axes[i].y*0.55;
            [[UIColor colorWithWhite:1 alpha:0.45] setFill];
            [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(x-r*0.4,y-r*0.4,r*0.8,r*0.8)] fill];
        } else {
            CGFloat fontScale=k.button==(BTN_L3|BTN_R3) ? .48 : (i<6 ? 1.23 : .74);
            NSDictionary *attrs=@{NSFontAttributeName:[UIFont systemFontOfSize:r*fontScale
                                                                        weight:UIFontWeightSemibold],
                                   NSForegroundColorAttributeName:[UIColor colorWithWhite:1 alpha:0.9]};
            CGSize size=[k.title sizeWithAttributes:attrs];
            [k.title drawAtPoint:CGPointMake(p.x-size.width*0.5,p.y-size.height*0.5) withAttributes:attrs];
        }
    }
}
@end

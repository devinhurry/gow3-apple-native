// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "TouchPad.h"

// Game dialogs may still arrive while the menu is open.
@interface G3QuickPanel : UIViewController @end
@implementation G3QuickPanel @end

// TouchNX-style floating gear. Keep it outside the pad so a hardware controller
// or a hidden pad never removes the way back to the touch layout.
@interface G3QuickMenu : UIButton <UIPopoverPresentationControllerDelegate>
@property(nonatomic,readonly) UIButton *graphics;
@property(nonatomic,copy) void (^updateHUD)(void);
- (instancetype)initWithOwner:(UIViewController *)owner pad:(G3TouchPad *)pad;
- (void)place;
@end

@implementation G3QuickMenu {
    __weak UIViewController *_owner, *_panel;
    __weak G3TouchPad *_pad;
    UITapGestureRecognizer *_recover;
    CGPoint _position, _start;
}
static UIButton *g3QuickRow(NSString *name, NSString *symbol) {
    UIButtonConfiguration *config=[UIButtonConfiguration plainButtonConfiguration];
    config.image=[UIImage systemImageNamed:symbol];
    config.imagePadding=12;
    config.title=name;
    config.baseForegroundColor=UIColor.labelColor;
    config.contentInsets=NSDirectionalEdgeInsetsMake(0,12,0,8);
    UIButton *button=[UIButton buttonWithConfiguration:config primaryAction:nil];
    button.contentHorizontalAlignment=UIControlContentHorizontalAlignmentLeading;
    [button.heightAnchor constraintEqualToConstant:44].active=YES;
    return button;
}
- (instancetype)initWithOwner:(UIViewController *)owner pad:(G3TouchPad *)pad {
    if (!(self=[super initWithFrame:CGRectMake(0,0,44,44)])) return nil;
    _owner=owner; _pad=pad;
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    NSArray *point=[prefs arrayForKey:@"G3QuickPosition"];
    // TouchNX defaults to the top centre. Here that would cover Options and the touchpad.
    _position=point.count==2 ? CGPointMake([point[0] doubleValue],[point[1] doubleValue]) : CGPointMake(.68,.02);
    self.alpha=[prefs objectForKey:@"G3QuickOpacity"] ? [prefs floatForKey:@"G3QuickOpacity"] : .75;
    [self setImage:[UIImage systemImageNamed:@"gearshape.fill"] forState:UIControlStateNormal];
    self.tintColor=UIColor.whiteColor;
    self.backgroundColor=[UIColor colorWithWhite:.12 alpha:.6];
    self.layer.cornerRadius=22;
    self.layer.borderWidth=.5;
    self.layer.borderColor=[UIColor colorWithWhite:1 alpha:.25].CGColor;
    self.accessibilityLabel=@"快捷菜单";
    self.accessibilityHint=@"轻点打开，拖动可移动";
    self.accessibilityIdentifier=@"game.quickMenu";
    [self addTarget:self action:@selector(openMenu) forControlEvents:UIControlEventTouchUpInside];
    [self addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(drag:)]];
    _graphics=g3QuickRow(@"画面设置",@"slider.horizontal.3");
    _graphics.showsMenuAsPrimaryAction=YES;
    _recover=[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(showGear)];
    _recover.numberOfTouchesRequired=3;
    _recover.numberOfTapsRequired=2;
    _recover.cancelsTouchesInView=NO;
    _recover.delaysTouchesEnded=NO;
    [owner.view addGestureRecognizer:_recover];
    [owner.view addSubview:self];
    [self place];
    return self;
}
- (CGRect)travel {
    UIView *parent=self.superview;
    UIEdgeInsets insets=parent.safeAreaInsets;
    return CGRectMake(22,22+insets.top,MAX(0,parent.bounds.size.width-44),
                      MAX(0,parent.bounds.size.height-insets.top-insets.bottom-44));
}
- (void)place {
    CGRect travel=self.travel;
    self.center=CGPointMake(travel.origin.x+travel.size.width*_position.x,
                            travel.origin.y+travel.size.height*_position.y);
    BOOL playing=!_pad.hidden && !_pad.editingLayout;
    _recover.enabled=playing && [NSUserDefaults.standardUserDefaults boolForKey:@"G3QuickHidden"];
    self.hidden=!playing || _recover.enabled;
    if (self.hidden && _panel) [_panel dismissViewControllerAnimated:NO completion:nil];
    if (_panel) _panel.popoverPresentationController.sourceRect=self.frame;
    if (!self.hidden && self.superview.subviews.lastObject!=self) [self.superview bringSubviewToFront:self];
}
- (void)drag:(UIPanGestureRecognizer *)gesture {
    if (gesture.state==UIGestureRecognizerStateBegan) {
        [self cancelTrackingWithEvent:nil];
        _start=self.center;
    }
    CGRect area=self.travel;
    CGPoint d=[gesture translationInView:self.superview];
    _position=CGPointMake(MIN(1,MAX(0,(_start.x+d.x-area.origin.x)/MAX(1,area.size.width))),
                          MIN(1,MAX(0,(_start.y+d.y-area.origin.y)/MAX(1,area.size.height))));
    [self place];
    if (gesture.state==UIGestureRecognizerStateEnded || gesture.state==UIGestureRecognizerStateCancelled)
        [NSUserDefaults.standardUserDefaults setObject:@[@(_position.x),@(_position.y)] forKey:@"G3QuickPosition"];
}
- (void)showGear {
    [NSUserDefaults.standardUserDefaults removeObjectForKey:@"G3QuickHidden"];
    [self place];
}
- (UIModalPresentationStyle)adaptivePresentationStyleForPresentationController:(UIPresentationController *)controller
                                                          traitCollection:(UITraitCollection *)traits {
    return UIModalPresentationNone;
}
- (void)openMenu {
    if (_owner.presentedViewController || self.hidden) return;
    [_pad reset];
    G3QuickPanel *panel=[G3QuickPanel new];
    _panel=panel;
    panel.modalPresentationStyle=UIModalPresentationPopover;
    panel.overrideUserInterfaceStyle=UIUserInterfaceStyleDark;
    UIPopoverPresentationController *popover=panel.popoverPresentationController;
    popover.sourceView=self.superview;
    popover.sourceRect=self.frame;
    popover.permittedArrowDirections=UIPopoverArrowDirectionAny;
    popover.delegate=self;
    UIButton *edit=g3QuickRow(@"编辑当前按键布局",@"hand.draw");
    edit.accessibilityIdentifier=@"game.quickMenu.layout";
    [edit addTarget:self action:@selector(editLayout) forControlEvents:UIControlEventTouchUpInside];
    UIButton *hide=g3QuickRow(@"隐藏悬浮按钮",@"eye.slash");
    [hide addTarget:self action:@selector(hideGear) forControlEvents:UIControlEventTouchUpInside];
    _graphics.hidden=!_graphics.menu;
    UIStackView *stack=[[UIStackView alloc] initWithArrangedSubviews:@[
        [self toggle:@"虚拟手柄" icon:@"gamecontroller" on:!_pad.controlsHidden action:@selector(changePad:)],
        edit,
        [self toggle:@"性能浮窗" icon:@"chart.bar" on:[NSUserDefaults.standardUserDefaults boolForKey:@"ShowGameFPS"]
               action:@selector(changeHUD:)],
        _graphics, [self opacityRow], hide]];
    stack.axis=UILayoutConstraintAxisVertical;
    UIScrollView *scroll=[[UIScrollView alloc] initWithFrame:panel.view.bounds];
    scroll.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
    [panel.view addSubview:scroll];
    stack.translatesAutoresizingMaskIntoConstraints=NO;
    [scroll addSubview:stack];
    [NSLayoutConstraint activateConstraints:@[
        [stack.widthAnchor constraintEqualToAnchor:scroll.frameLayoutGuide.widthAnchor constant:-16],
        [stack.leadingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.leadingAnchor constant:8],
        [stack.topAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.topAnchor constant:8],
        [stack.bottomAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.bottomAnchor constant:-8]
    ]];
    panel.preferredContentSize=CGSizeMake(280,_graphics.hidden ? 236 : 280);
    [_owner presentViewController:panel animated:YES completion:nil];
}
- (UIStackView *)toggle:(NSString *)name icon:(NSString *)icon on:(BOOL)on action:(SEL)action {
    UIButton *label=g3QuickRow(name,icon);
    label.userInteractionEnabled=NO;
    label.isAccessibilityElement=NO;
    UISwitch *toggle=[UISwitch new];
    toggle.accessibilityLabel=name;
    toggle.on=on;
    [toggle addTarget:self action:action forControlEvents:UIControlEventValueChanged];
    UIStackView *row=[[UIStackView alloc] initWithArrangedSubviews:@[label,toggle]];
    row.alignment=UIStackViewAlignmentCenter;
    return row;
}
- (UIStackView *)opacityRow {
    UILabel *label=[UILabel new];
    label.text=@"齿轮不透明度";
    label.font=[UIFont systemFontOfSize:14];
    [label setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UISlider *slider=[UISlider new];
    slider.minimumValue=.2;
    slider.value=self.alpha;
    slider.accessibilityLabel=label.text;
    [slider addTarget:self action:@selector(opacity:) forControlEvents:UIControlEventValueChanged];
    UIStackView *row=[[UIStackView alloc] initWithArrangedSubviews:@[label,slider]];
    row.spacing=12;
    row.layoutMarginsRelativeArrangement=YES;
    row.layoutMargins=UIEdgeInsetsMake(0,12,0,4);
    [row.heightAnchor constraintEqualToConstant:44].active=YES;
    return row;
}
- (void)changePad:(UISwitch *)sender { _pad.controlsHidden=!sender.on; }
- (void)changeHUD:(UISwitch *)sender {
    [NSUserDefaults.standardUserDefaults setBool:sender.on forKey:@"ShowGameFPS"];
    [self refreshHUD];
}
- (void)refreshHUD { self.updateHUD(); }
- (void)opacity:(UISlider *)slider {
    self.alpha=slider.value;
    [NSUserDefaults.standardUserDefaults setFloat:slider.value forKey:@"G3QuickOpacity"];
}
- (void)hideGear {
    [_panel dismissViewControllerAnimated:YES completion:^{
        [NSUserDefaults.standardUserDefaults setBool:YES forKey:@"G3QuickHidden"];
        [self place];
        UIAlertController *hint=[UIAlertController alertControllerWithTitle:@"已隐藏悬浮按钮"
            message:@"三指双击屏幕可重新显示。" preferredStyle:UIAlertControllerStyleAlert];
        [hint addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleDefault handler:nil]];
        [self->_owner presentViewController:hint animated:YES completion:nil];
    }];
}
- (void)editLayout {
    [_panel dismissViewControllerAnimated:YES completion:^{
        __weak G3QuickMenu *owner=self;
        [self->_pad editLayoutWithCompletion:^{ [owner place]; [owner refreshHUD]; }];
        [self refreshHUD];
        [self place];
    }];
}
@end

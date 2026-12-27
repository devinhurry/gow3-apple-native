// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "PadRumble.h"
#include <math.h>

static NSString *const G3RumbleEnabledKey=@"G3GameRumbleEnabled";
static NSString *const G3RumbleStrengthKey=@"G3GameRumbleStrength";

@interface G3LauncherControls : UIView
- (void)reset;
@end

@implementation G3LauncherControls {
    UIButton *_label;
    UISwitch *_rumble;
    UIView *_rule;
    UILabel *_strength, *_percent;
    UISlider *_slider;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    _label=g3Button(self,@"游戏震动",self,@selector(toggle));
    _label.contentHorizontalAlignment=UIControlContentHorizontalAlignmentLeft;
    [_label setTitleColor:g3Ivory() forState:UIControlStateNormal];
    _label.isAccessibilityElement=NO;
    _rumble=[UISwitch new];
    _rumble.accessibilityLabel=_label.currentTitle;
    _rumble.accessibilityIdentifier=G3RumbleEnabledKey;
    _rumble.onTintColor=[UIColor colorWithRed:.63 green:.13 blue:.07 alpha:1];
    [_rumble addTarget:self action:@selector(changeRumble) forControlEvents:UIControlEventValueChanged];
    [_rumble sizeToFit];
    [self addSubview:_rumble];
    _rule=g3Rule(self);
    _strength=g3Text(self,@"震动强度");
    _strength.textAlignment=NSTextAlignmentLeft;
    _percent=g3Text(self,nil);
    _percent.textAlignment=NSTextAlignmentRight;
    _percent.textColor=g3Gold();
    _strength.isAccessibilityElement=_percent.isAccessibilityElement=NO;
    _slider=[UISlider new];
    _slider.maximumValue=G3RumbleFullStrength;
    _slider.minimumTrackTintColor=g3Gold();
    _slider.maximumTrackTintColor=[g3Ivory() colorWithAlphaComponent:.3];
    _slider.accessibilityLabel=_strength.text;
    _slider.accessibilityIdentifier=G3RumbleStrengthKey;
    [_slider addTarget:self action:@selector(changeStrength) forControlEvents:UIControlEventValueChanged];
    [self addSubview:_slider];
    [NSUserDefaults.standardUserDefaults registerDefaults:@{
        G3RumbleEnabledKey:@YES, G3RumbleStrengthKey:@(G3RumbleFullStrength)}];
    [self reload];
    return self;
}
- (void)apply {
    unsigned percent=(unsigned)_slider.value;
    _percent.text=[NSString stringWithFormat:@"%u%%",percent];
    _slider.accessibilityValue=_percent.text;
    _slider.enabled=_rumble.on;
    _strength.alpha=_percent.alpha=_rumble.on ? 1 : .5;
    g3_pad_set_vibration_percent(_rumble.on ? percent : 0);
}
- (void)reload {
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    _rumble.on=[defaults boolForKey:G3RumbleEnabledKey];
    _slider.value=[defaults integerForKey:G3RumbleStrengthKey];
    [self apply];
}
- (void)toggle {
    [_rumble setOn:!_rumble.on animated:YES];
    [self changeRumble];
}
- (void)changeRumble {
    [NSUserDefaults.standardUserDefaults setBool:_rumble.on forKey:G3RumbleEnabledKey];
    [self apply];
}
- (void)changeStrength {
    _slider.value=roundf(_slider.value);
    [NSUserDefaults.standardUserDefaults setInteger:(NSInteger)_slider.value forKey:G3RumbleStrengthKey];
    [self apply];
}
- (void)reset {
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    [defaults removeObjectForKey:G3RumbleEnabledKey];
    [defaults removeObjectForKey:G3RumbleStrengthKey];
    [self reload];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat width=self.bounds.size.width,row=self.bounds.size.height/4;
    CGFloat size=MIN(23,MAX(14,row*.28)),sw=_rumble.bounds.size.width;
    _label.titleLabel.font=_strength.font=[UIFont systemFontOfSize:size weight:UIFontWeightMedium];
    _percent.font=[UIFont monospacedDigitSystemFontOfSize:size weight:UIFontWeightMedium];
    _label.frame=CGRectMake(0,0,MAX(0,width-sw-9),row);
    _rumble.center=CGPointMake(width-sw/2-4,row/2);
    _rule.frame=CGRectMake(0,row,width,.5);
    CGFloat valueWidth=size*3.25,labelWidth=size*4.5;
    _strength.frame=CGRectMake(0,row,labelWidth,row);
    _percent.frame=CGRectMake(width-valueWidth-4,row,valueWidth,row);
    CGFloat track=width-labelWidth-valueWidth-24;
    _slider.frame=track>=150 ? CGRectMake(labelWidth+8,row,track,row) :
                              CGRectMake(0,2*row,width,row);
}
@end

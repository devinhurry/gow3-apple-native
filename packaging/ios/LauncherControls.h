// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "PadRumble.h"
#import "PadSkin.h"
#include <math.h>

static NSString *const G3RumbleEnabledKey=@"G3GameRumbleEnabled";
static NSString *const G3RumbleStrengthKey=@"G3GameRumbleStrength";

@interface G3LauncherControls : UIView
- (void)reset;
- (void)reloadSkin;
@end

@implementation G3LauncherControls {
    UIButton *_label;
    UISwitch *_rumble;
    UIView *_rule;
    UILabel *_strength, *_percent;
    UISlider *_slider, *_opacity;
    UILabel *_opacityLabel, *_opacityPercent;
    UILabel *_skinLabel;
    UIButton *_skin;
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
    _opacityLabel=g3Text(self,@"悬浮按钮不透明度");
    _opacityLabel.textAlignment=NSTextAlignmentLeft;
    _opacityPercent=g3Text(self,nil);
    _opacityPercent.textColor=g3Gold();
    _opacity=[UISlider new];
    _opacity.minimumValue=.2;
    _opacity.minimumTrackTintColor=g3Gold();
    _opacity.maximumTrackTintColor=_slider.maximumTrackTintColor;
    _opacity.accessibilityLabel=_opacityLabel.text;
    [_opacity addTarget:self action:@selector(changeOpacity) forControlEvents:UIControlEventValueChanged];
    [self addSubview:_opacity];
    _skinLabel=g3Text(self,@"虚拟按键皮肤");
    _skinLabel.textAlignment=NSTextAlignmentLeft;
    _skin=g3Button(self,nil,nil,NULL);
    _skin.contentHorizontalAlignment=UIControlContentHorizontalAlignmentRight;
    [NSUserDefaults.standardUserDefaults registerDefaults:@{@"G3QuickOpacity":@.75,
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
- (void)reloadSkin {
    __weak G3LauncherControls *owner=self;
    g3SkinPicker(_skin,g3SavedSkin(),^(const G3PadSkin *skin){
        g3SaveSkin(skin);
        [owner reloadSkin];
    });
}
- (void)reload {
    [self reloadSkin];
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    _opacity.value=[defaults floatForKey:@"G3QuickOpacity"];
    _opacityPercent.text=[NSString stringWithFormat:@"%.0f%%",_opacity.value*100];
    _rumble.on=[defaults boolForKey:G3RumbleEnabledKey];
    _slider.value=[defaults integerForKey:G3RumbleStrengthKey];
    [self apply];
}
- (void)changeOpacity {
    [NSUserDefaults.standardUserDefaults setFloat:_opacity.value forKey:@"G3QuickOpacity"];
    _opacityPercent.text=[NSString stringWithFormat:@"%.0f%%",_opacity.value*100];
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
    [defaults removeObjectForKey:@"G3QuickOpacity"];
    [defaults removeObjectForKey:G3RumbleEnabledKey];
    [defaults removeObjectForKey:G3RumbleStrengthKey];
    g3SaveSkin(&g3PadSkins[0]);
    [self reload];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat width=self.bounds.size.width,row=self.bounds.size.height/4;
    CGFloat size=MIN(23,MAX(14,row*.28)),sw=_rumble.bounds.size.width;
    _label.titleLabel.font=_strength.font=[UIFont systemFontOfSize:size weight:UIFontWeightMedium];
    _percent.font=[UIFont monospacedDigitSystemFontOfSize:size weight:UIFontWeightMedium];
    CGFloat valueWidth=size*3.25,labelWidth=size*4.5;
    _opacityLabel.font=_strength.font;
    _opacityPercent.font=_percent.font;
    CGFloat labelSpace=MIN(width*.5,size*8.5), offset=labelSpace+8;
    BOOL narrow=width-offset-valueWidth<115;
    if (narrow) row=self.bounds.size.height/5;
    _label.frame=CGRectMake(0,0,MAX(0,width-sw-9),row);
    _rumble.center=CGPointMake(width-sw/2-4,row/2);
    _rule.frame=CGRectMake(0,row,width,.5);
    _strength.frame=CGRectMake(0,row,labelWidth,narrow ? row*.6 : row);
    _percent.frame=CGRectMake(width-valueWidth,row,valueWidth,_strength.frame.size.height);
    _slider.frame=narrow ? CGRectMake(0,row*1.6,width,row*.8) : CGRectMake(offset,row,width-offset-valueWidth-12,row);
    CGFloat bottom=narrow ? row*2.5 : row*2;
    _opacityLabel.frame=CGRectMake(0,bottom,narrow ? width-valueWidth : labelSpace,_strength.frame.size.height);
    _opacityPercent.frame=CGRectMake(width-valueWidth,bottom,valueWidth,_strength.frame.size.height);
    _opacity.frame=CGRectOffset(_slider.frame,0,bottom-row);
    _skinLabel.font=_skin.titleLabel.font=_strength.font;
    CGFloat skinTop=ceil(self.bounds.size.height-row),split=floor(width*.48);
    CGFloat skinHeight=floor(self.bounds.size.height)-skinTop;
    _skinLabel.frame=CGRectMake(0,skinTop,split,skinHeight);
    _skin.frame=CGRectMake(split,skinTop,floor(width)-split,skinHeight);
}
@end

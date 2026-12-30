// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import "MobileQualitySettings.h"
#import "ColorMenu.h"

enum { G3QualityChoices=2+G3ColorCount, G3QualityRows=G3QualityChoices+(G3EffectCount+1)/2 };

@interface G3LauncherQuality : UIView
- (void)reset;
@end

@implementation G3LauncherQuality {
    G3LauncherChoice *_samples, *_shake;
    G3LauncherChoice *_color[G3ColorCount];
    UISwitch *_switches[G3EffectCount];
    UIButton *_labels[G3EffectCount];
    UIView *_rules[G3QualityRows-1];
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    _samples=[[G3LauncherChoice alloc] initWithName:@"抗锯齿 (MSAA)"];
    [self addSubview:_samples];
    _shake=[[G3LauncherChoice alloc] initWithName:@"镜头抖动"];
    [self addSubview:_shake];
    for (unsigned i=0;i<G3ColorCount;++i) {
        _color[i]=[[G3LauncherChoice alloc] initWithName:g3ColorNames[i]];
        [self addSubview:_color[i]];
    }
    NSString *const names[G3EffectCount]={
        [G3Shadows]=@"动态阴影", [G3SSAO]=@"环境光遮蔽",
        [G3MotionBlur]=@"动态模糊", [G3DepthOfField]=@"景深",
        [G3Bloom]=@"泛光", [G3SoftParticles]=@"软粒子", [G3ReduceTextures]=@"降低纹理"
    };
    for (unsigned i=0;i<G3EffectCount;++i) {
        UIButton *label=g3Button(self,names[i],self,@selector(toggle:));
        _labels[i]=label;
        label.tag=i;
        label.contentHorizontalAlignment=UIControlContentHorizontalAlignmentLeft;
        [label setTitleColor:g3Ivory() forState:UIControlStateNormal];
        label.isAccessibilityElement=NO;
        UISwitch *control=[UISwitch new];
        _switches[i]=control;
        control.tag=i;
        control.accessibilityLabel=names[i];
        control.accessibilityIdentifier=@(g3EffectKeys[i]);
        control.onTintColor=[UIColor colorWithRed:.63 green:.13 blue:.07 alpha:1];
        [control addTarget:self action:@selector(save:) forControlEvents:UIControlEventValueChanged];
        [control sizeToFit];
        [self addSubview:control];
    }
    for (unsigned i=0;i<G3QualityRows-1;++i) _rules[i]=g3Rule(self);
    [self reload];
    return self;
}
- (void)toggle:(UIButton *)sender {
    UISwitch *control=_switches[sender.tag];
    [control setOn:!control.on animated:YES];
    [self save:control];
}
- (void)save:(UISwitch *)control {
    [NSUserDefaults.standardUserDefaults setBool:control.on forKey:@(g3EffectKeys[control.tag])];
}
- (void)reset {
    g3ResetMobileQuality(NSUserDefaults.standardUserDefaults);
    [self reload];
}
- (void)reload {
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    G3PlayQuality quality=g3MobileQuality(defaults);
    G3DisplaySettings display=g3MobileDisplay(defaults);
    __weak G3LauncherQuality *owner=self;
    NSMutableArray<UIAction *> *items=[NSMutableArray array];
    for (NSNumber *samples in @[@1,@2]) {
        NSString *title=samples.intValue==1 ? @"1×（默认）" : @"2×";
        UIAction *item=[UIAction actionWithTitle:title image:nil identifier:nil handler:^(UIAction *action) {
            [defaults setObject:samples forKey:G3SamplesKey];
            [owner reload];
        }];
        item.state=quality.singleSample==(samples.intValue==1) ? UIMenuElementStateOn : UIMenuElementStateOff;
        [items addObject:item];
    }
    [_samples show:items[quality.singleSample ? 0 : 1].title
              menu:[UIMenu menuWithTitle:@"抗锯齿 (MSAA)" children:items]];
    NSMutableArray<UIAction *> *levels=[NSMutableArray array];
    NSString *selected=nil;
    for (NSNumber *percent in g3CameraShakeLevels()) {
        NSString *title=percent.intValue==0 ? @"关闭" : percent.intValue==100 ? @"100%（默认）" :
                        [NSString stringWithFormat:@"%@%%",percent];
        UIAction *item=[UIAction actionWithTitle:title image:nil identifier:nil handler:^(UIAction *action) {
            [defaults setObject:percent forKey:G3CameraShakeKey];
            [owner reload];
        }];
        if (percent.unsignedIntValue==quality.cameraShakePercent) {
            selected=title;
            item.state=UIMenuElementStateOn;
        }
        [levels addObject:item];
    }
    [_shake show:selected menu:[UIMenu menuWithTitle:@"镜头抖动" children:levels]];
    for (unsigned i=0;i<G3ColorCount;++i) {
        NSMutableArray<UIAction *> *options=[NSMutableArray array];
        NSString *current=nil;
        for (unsigned n=g3ColorOptions[i].min;n<=g3ColorOptions[i].max;n+=g3ColorOptions[i].step) {
            NSString *title=g3ColorLabel(i,n);
            UIAction *item=[UIAction actionWithTitle:title image:nil identifier:nil handler:^(UIAction *action) {
                [defaults setInteger:n forKey:@(g3ColorOptions[i].key)];
                [owner reload];
            }];
            if (display.value[i]==n) {
                current=title;
                item.state=UIMenuElementStateOn;
            }
            [options addObject:item];
        }
        [_color[i] show:current menu:[UIMenu menuWithTitle:g3ColorNames[i] children:options]];
    }
    for (unsigned i=0;i<G3EffectCount;++i) _switches[i].on=quality.enabled[i];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat width=self.bounds.size.width,row=self.bounds.size.height/G3QualityRows;
    _samples.frame=CGRectMake(0,0,width,row);
    _shake.frame=CGRectMake(0,row,width,row);
    for (unsigned i=0;i<G3ColorCount;++i) _color[i].frame=CGRectMake(0,(i+2)*row,width,row);
    CGFloat gap=width*.075,cell=(width-gap)/2;
    for (unsigned i=0;i<G3QualityRows-1;++i) _rules[i].frame=CGRectMake(0,(i+1)*row,width,.5);
    for (unsigned i=0;i<G3EffectCount;++i) {
        CGFloat x=(i%2)*(cell+gap),y=(G3QualityChoices+i/2)*row;
        CGFloat sw=_switches[i].bounds.size.width;
        _switches[i].center=CGPointMake(x+cell-sw/2-4,y+row/2);
        _labels[i].frame=CGRectMake(x,y,MAX(0,cell-sw-9),row);
        _labels[i].titleLabel.font=[UIFont systemFontOfSize:MIN(23,MAX(14,row*.28)) weight:UIFontWeightMedium];
    }
}
@end

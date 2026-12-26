// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#import <os/proc.h>
#import "PlayAspect.h"

// Keep the same UIActions for menu selection and the adjacent step buttons.
@interface G3LauncherChoice : UIView
- (instancetype)initWithName:(NSString *)name;
- (void)show:(NSString *)value menu:(UIMenu *)menu;
@end

static UIColor *g3Gold(void) { return [UIColor colorWithRed:.94 green:.75 blue:.46 alpha:1]; }
static UIColor *g3Ivory(void) { return [UIColor colorWithRed:1 green:.92 blue:.78 alpha:1]; }
static UIFont *g3TitleFont(CGFloat size) {
    return [UIFont fontWithName:@"SongtiSC-Black" size:size] ?: [UIFont systemFontOfSize:size weight:UIFontWeightBold];
}
static UIButton *g3Button(UIView *parent, NSString *text, id target, SEL action) {
    UIButton *button=[UIButton buttonWithType:UIButtonTypeCustom];
    [button setTitle:text forState:UIControlStateNormal];
    [button setTitleColor:g3Gold() forState:UIControlStateNormal];
    [button setTitleColor:UIColor.whiteColor forState:UIControlStateHighlighted];
    [button setTitleColor:[g3Ivory() colorWithAlphaComponent:.5] forState:UIControlStateDisabled];
    button.tintColor=g3Gold();
    button.titleLabel.adjustsFontSizeToFitWidth=YES;
    button.titleLabel.minimumScaleFactor=.65;
    if (action) [button addTarget:target action:action forControlEvents:UIControlEventTouchUpInside];
    [parent addSubview:button];
    return button;
}
static UILabel *g3Text(UIView *parent, NSString *text) {
    UILabel *label=[UILabel new];
    label.text=text;
    label.textColor=g3Ivory();
    label.textAlignment=NSTextAlignmentCenter;
    label.adjustsFontSizeToFitWidth=YES;
    label.minimumScaleFactor=.68;
    [parent addSubview:label];
    return label;
}
static UIView *g3Rule(UIView *parent) {
    UIView *rule=[UIView new];
    rule.backgroundColor=[g3Gold() colorWithAlphaComponent:.38];
    [parent addSubview:rule];
    return rule;
}

@implementation G3LauncherChoice {
    UILabel *_name;
    UIButton *_previous, *_value, *_next;
    UIAction *_leftAction, *_rightAction;
}
- (instancetype)initWithName:(NSString *)name {
    if (!(self=[super initWithFrame:CGRectZero])) return nil;
    _name=g3Text(self,name);
    _name.textAlignment=NSTextAlignmentLeft;
    _previous=g3Button(self,@"‹",nil,NULL);
    _value=g3Button(self,@"",nil,NULL);
    _next=g3Button(self,@"›",nil,NULL);
    _previous.accessibilityLabel=[name stringByAppendingString:@"上一项"];
    _value.accessibilityLabel=name;
    _next.accessibilityLabel=[name stringByAppendingString:@"下一项"];
    _value.showsMenuAsPrimaryAction=YES;
    return self;
}
- (void)show:(NSString *)value menu:(UIMenu *)menu {
    _value.menu=menu;
    _value.accessibilityValue=value;
    [_value setTitle:value forState:UIControlStateNormal];
    NSArray<UIAction *> *items=(NSArray<UIAction *> *)menu.children;
    NSUInteger count=items.count;
    NSParameterAssert(count>0);
    NSUInteger selected=[items indexOfObjectPassingTest:^BOOL(UIAction *item,NSUInteger index,BOOL *stop) {
        return item.state==UIMenuElementStateOn;
    }];
    if (_leftAction) [_previous removeAction:_leftAction forControlEvents:UIControlEventTouchUpInside];
    if (_rightAction) [_next removeAction:_rightAction forControlEvents:UIControlEventTouchUpInside];
    _leftAction=items[selected==NSNotFound ? count-1 : (selected+count-1)%count];
    _rightAction=items[selected==NSNotFound ? 0 : (selected+1)%count];
    [_previous addAction:_leftAction forControlEvents:UIControlEventTouchUpInside];
    [_next addAction:_rightAction forControlEvents:UIControlEventTouchUpInside];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat w=self.bounds.size.width,h=self.bounds.size.height;
    CGFloat group=MIN(w*.64,MAX(176,w*.46)),font=MIN(23,MAX(14,h*.28));
    _name.frame=CGRectMake(0,0,w-group,h);
    _name.font=[UIFont systemFontOfSize:font weight:UIFontWeightMedium];
    _previous.frame=CGRectMake(w-group,0,44,h);
    _value.frame=CGRectMake(w-group+44,0,group-88,h);
    _next.frame=CGRectMake(w-44,0,44,h);
    _value.titleLabel.font=[UIFont systemFontOfSize:font*.94 weight:UIFontWeightMedium];
    _previous.titleLabel.font=_next.titleLabel.font=[UIFont systemFontOfSize:font*1.65 weight:UIFontWeightLight];
}
@end

@interface G3Launcher : UIView
@property(nonatomic,readonly) UIButton *play, *choose, *editions;
@property(nonatomic,readonly) G3LauncherChoice *scene, *output, *rate;
@property(nonatomic,readonly) UISwitch *hud, *performance, *audio;
@property(nonatomic,copy) void (^resetPage)(BOOL diagnostics);
- (void)summary:(NSString *)scene outputWidth:(unsigned)width cap:(unsigned)cap;
- (void)discovery:(NSString *)status;
- (void)game:(NSString *)rom graphics:(BOOL)found fingerprint:(NSString *)number issue:(NSString *)issue;
@end

@implementation G3Launcher {
    UIImageView *_background, *_title;
    UIImage *_stroke;
    UIView *_home, *_settings, *_display, *_logs, *_top, *_bottom, *_divider;
    UILabel *_credit, *_build, *_ornament, *_memory, *_message, *_heading, *_foot;
    UIButton *_open, *_back, *_reset, *_graphics, *_diagnostics, *_rom;
    NSArray<UILabel *> *_captions;
    NSArray<UIView *> *_rules;
    NSString *_resolution;
    unsigned _width, _cap;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    self.backgroundColor=[UIColor colorWithRed:.08 green:.035 blue:.025 alpha:1];
    NSBundle *bundle=NSBundle.mainBundle;
    NSString *root=[bundle.resourcePath stringByAppendingPathComponent:@"Launcher"];
    NSDictionary *build=[NSDictionary dictionaryWithContentsOfFile:[root stringByAppendingPathComponent:@"Build.plist"]];
    _background=[[UIImageView alloc] initWithImage:[UIImage imageWithContentsOfFile:[root stringByAppendingPathComponent:@"Backdrop.jpg"]]];
    [self addSubview:_background];
    _home=[UIView new]; [self addSubview:_home];
    _title=[[UIImageView alloc] initWithImage:[UIImage imageWithContentsOfFile:[root stringByAppendingPathComponent:@"Title.png"]]];
    _title.isAccessibilityElement=YES;
    _title.accessibilityLabel=@"战神 III 重制版";
    [_home addSubview:_title];
    _stroke=[UIImage imageWithContentsOfFile:[root stringByAppendingPathComponent:@"Stroke.png"]];
    _credit=g3Text(_home,@"@南方");
    _play=g3Button(_home,@"▶   启 动 游 戏   ◀",nil,NULL);
    _play.accessibilityLabel=@"启动游戏";
    _play.accessibilityIdentifier=@"launcher.play";
    [_play setBackgroundImage:_stroke forState:UIControlStateNormal];
    [_play setTitleColor:g3Ivory() forState:UIControlStateNormal];
    _open=g3Button(_home,@"设置",self,@selector(openSettings));
    _open.accessibilityLabel=@"设置";
    _open.accessibilityIdentifier=@"launcher.settings";
    _message=g3Text(_home,nil);
    _message.numberOfLines=2;
    _ornament=g3Text(_home,@"──────  ◆  Ω  ◆  ──────");
    _ornament.textColor=g3Gold();
    _rom=g3Button(_home,@"游戏镜像",self,@selector(importFile));
    _editions=g3Button(_home,@"选择镜像 ▾",nil,NULL);
    _editions.showsMenuAsPrimaryAction=YES;
    _choose=g3Button(_home,@"图形包",nil,NULL);
    _editions.hidden=YES;
    _memory=g3Text(_home,nil);
    _build=g3Text(_home,[NSString stringWithFormat:@"v%@　·　构建 %@　·　%@　·　%@",
        [bundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"],
        [bundle objectForInfoDictionaryKey:@"CFBundleVersion"],build[@"revision"],build[@"date"]]);
    _build.textColor=[g3Ivory() colorWithAlphaComponent:.75];
    _settings=[UIView new]; [self addSubview:_settings];
    _settings.backgroundColor=[UIColor colorWithWhite:.025 alpha:.74];
    _heading=g3Text(_settings,@"设 置");
    _back=g3Button(_settings,@"‹  返回",self,@selector(goBack));
    _reset=g3Button(_settings,@"恢复默认",self,@selector(reset));
    _graphics=g3Button(_settings,@" 画面显示",self,@selector(showTab:));
    _diagnostics=g3Button(_settings,@" 诊断日志",self,@selector(showTab:));
    [_graphics setImage:[UIImage systemImageNamed:@"display"] forState:UIControlStateNormal];
    [_diagnostics setImage:[UIImage systemImageNamed:@"waveform.path.ecg"] forState:UIControlStateNormal];
    _top=g3Rule(_settings); _bottom=g3Rule(_settings); _divider=g3Rule(_settings);
    _display=[UIView new]; [_settings addSubview:_display];
    _logs=[UIView new]; [_settings addSubview:_logs];
    _scene=[[G3LauncherChoice alloc] initWithName:@"内部渲染"];
    _output=[[G3LauncherChoice alloc] initWithName:@"输出分辨率"];
    _rate=[[G3LauncherChoice alloc] initWithName:@"帧率上限"];
    for (UIView *row in @[_scene,_output,_rate]) [_display addSubview:row];
    _hud=[UISwitch new]; _performance=[UISwitch new]; _audio=[UISwitch new];
    _captions=@[g3Text(_display,@"性能浮窗"),g3Text(_logs,@"性能诊断"),g3Text(_logs,@"掉音诊断")];
    _rules=@[g3Rule(_display),g3Rule(_display),g3Rule(_display),g3Rule(_logs)];
    NSUInteger i=0;
    for (UISwitch *control in @[_hud,_performance,_audio]) {
        UILabel *caption=_captions[i++];
        caption.textAlignment=NSTextAlignmentLeft;
        control.accessibilityLabel=caption.text;
        control.onTintColor=[UIColor colorWithRed:.63 green:.13 blue:.07 alpha:1];
        [control sizeToFit];
        [caption.superview addSubview:control];
    }
    _foot=g3Text(_settings,nil);
    _foot.textColor=[g3Ivory() colorWithAlphaComponent:.8];
    [self discovery:@"正在检查镜像"];
    [self goBack];
    return self;
}
- (void)importFile { [_choose sendActionsForControlEvents:UIControlEventTouchUpInside]; }
- (void)openSettings {
    [self showTab:_graphics];
    _settings.hidden=NO; _home.hidden=YES;
    UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,_heading);
}
- (void)goBack {
    _settings.hidden=YES; _home.hidden=NO;
    [self setNeedsLayout];
    UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,_open);
}
- (void)showTab:(UIButton *)sender {
    _display.hidden=sender!=_graphics;
    _logs.hidden=!_display.hidden;
    for (UIButton *button in @[_graphics,_diagnostics]) {
        button.selected=button==sender;
        [button setBackgroundImage:button.selected ? _stroke : nil forState:UIControlStateNormal];
    }
    _foot.text=_logs.hidden ? @"更改将在下次启动游戏时生效" : @"下次启动游戏时记录到 log.txt";
}
- (void)reset { self.resetPage(!_logs.hidden); }
- (void)discovery:(NSString *)status {
    _message.text=status;
    _play.enabled=_choose.enabled=_editions.enabled=_rom.enabled=NO;
    _open.enabled=NO;
}
- (void)game:(NSString *)rom graphics:(BOOL)found fingerprint:(NSString *)number issue:(NSString *)issue {
    _open.enabled=_choose.enabled=_editions.enabled=_rom.enabled=YES;
    _play.enabled=rom && found;
    _message.text=issue;
    _rom.hidden=!_editions.hidden;
    [_rom setTitle:rom ? @"✓ 游戏镜像" : @"导入游戏镜像" forState:UIControlStateNormal];
    [_editions setTitle:rom ? @"✓ 游戏镜像 ▾" : @"选择镜像 ▾" forState:UIControlStateNormal];
    _rom.accessibilityValue=_editions.accessibilityValue=rom;
    [_choose setTitle:[NSString stringWithFormat:@"%@图形包 %@",found ? @"✓ " : @"导入",number] forState:UIControlStateNormal];
    _choose.accessibilityHint=_rom.accessibilityHint=@"选择本地游戏镜像或图形包";
    [self setNeedsLayout];
}
- (void)summary:(NSString *)scene outputWidth:(unsigned)width cap:(unsigned)cap {
    _resolution=scene; _width=width; _cap=cap;
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGRect safe=self.safeAreaLayoutGuide.layoutFrame;
    CGFloat w=safe.size.width,h=safe.size.height;
    if (w<1 || h<1) return;
    CGFloat x=safe.origin.x,y=safe.origin.y,mid=CGRectGetMidX(safe);
    CGFloat u=MIN(7,MIN(h/100,w/120));
    _background.frame=self.bounds;
    _background.contentMode=w<h ? UIViewContentModeScaleAspectFill : UIViewContentModeScaleToFill;
    _home.frame=_settings.frame=self.bounds;
    CGFloat logo=MIN(w,115*u);
    _title.frame=CGRectMake(mid-logo/2,y+.024*h,logo,logo/4.14);
    _credit.font=[UIFont systemFontOfSize:MAX(13,u*3.1) weight:UIFontWeightMedium];
    _credit.frame=CGRectMake(x,CGRectGetMaxY(_title.frame),w,MAX(18,u*4.4));
    CGFloat row=MAX(44,13*u),menuWidth=MIN(w,MAX(285,74*u));
    _play.titleLabel.font=g3TitleFont(MAX(18,5.7*u));
    _play.frame=CGRectMake(mid-menuWidth/2,y+.53*h-row,menuWidth,row);
    _open.frame=CGRectOffset(_play.frame,0,row);
    CGFloat output=_width ? g3PlayOutputHeight(_width,MAX(self.bounds.size.width,self.bounds.size.height),MIN(self.bounds.size.width,self.bounds.size.height)) :
        MIN(self.bounds.size.width,self.bounds.size.height)*self.contentScaleFactor;
    NSString *summary=[NSString stringWithFormat:@"%@ / %.0fp   %@",
        _resolution,output,_cap ? @"30 FPS" : @"帧率自动"];
    _open.accessibilityValue=summary;
    NSMutableAttributedString *title=[[NSMutableAttributedString alloc] initWithString:summary attributes:@{
        NSFontAttributeName:[UIFont systemFontOfSize:MAX(13,3.45*u) weight:UIFontWeightMedium],
        NSForegroundColorAttributeName:g3Ivory()}];
    [title appendAttributedString:[[NSAttributedString alloc] initWithString:@"   设 置" attributes:@{
        NSFontAttributeName:g3TitleFont(4.7*u),NSForegroundColorAttributeName:g3Gold()}]];
    [_open setAttributedTitle:title forState:UIControlStateNormal];
    _message.frame=CGRectMake(x,CGRectGetMaxY(_open.frame),w,MAX(32,h*.103));
    _message.font=[UIFont systemFontOfSize:MAX(12,3*u)];
    CGFloat footer=MIN(w,MAX(356,u*94)),start=mid-footer/2;
    _ornament.frame=CGRectMake(start,y+.763*h,footer,.06*h);
    _ornament.font=g3TitleFont(3.6*u);
    CGFloat line=CGRectGetMidY(safe)+.37*h;
    size_t bytes=os_proc_available_memory();
    _memory.text=bytes ? [NSString stringWithFormat:@"可用内存 %.2f GB",bytes/1073741824.] : @"可用内存 —";
    _editions.frame=_rom.frame=CGRectMake(start,line-22,footer*.3,44);
    _choose.frame=CGRectMake(start+footer*.3,line-22,footer*.37,44);
    _memory.frame=CGRectMake(start+footer*.67,line-22,footer*.33,44);
    _build.frame=CGRectMake(x,y+.925*h,w,.06*h);
    _build.font=[UIFont systemFontOfSize:MAX(11,2.6*u)];
    _editions.titleLabel.font=_rom.titleLabel.font=_choose.titleLabel.font=_memory.font=
        [UIFont systemFontOfSize:MAX(12,3*u) weight:UIFontWeightMedium];
    [self layoutSettings:safe unit:u];
}
- (void)layoutSettings:(CGRect)safe unit:(CGFloat)u {
    CGFloat w=safe.size.width,h=safe.size.height;
    CGFloat left=safe.origin.x+w*.045, top=safe.origin.y;
    CGFloat right=CGRectGetMaxX(safe)-w*.045;
    _heading.font=g3TitleFont(6*u);
    _heading.frame=CGRectMake(left,top,w*.91,h*.19);
    _back.frame=CGRectMake(left,top,90,h*.19);
    _reset.frame=CGRectMake(right-105,top,105,h*.19);
    _back.titleLabel.font=_reset.titleLabel.font=[UIFont systemFontOfSize:MAX(14,3.4*u)];
    _top.frame=CGRectMake(left,top+h*.19,w*.91,1);
    _bottom.frame=CGRectMake(left,top+h*.85,w*.91,1);
    _foot.frame=CGRectMake(left,CGRectGetMaxY(_bottom.frame),w*.91,h*.14);
    _foot.font=[UIFont systemFontOfSize:MAX(12,3*u)];
    CGFloat row=MIN(94,MAX(44,h*.135)),origin=top+.52*h-row*2;
    CGFloat split=left+w*.28;
    _divider.frame=CGRectMake(split,origin,1,row*4);
    BOOL compact=w<560;
    if (compact) {
        row=MIN(78,MAX(44,h*.112));
        origin=top+h*.36;
        split=left-w*.045;
    }
    _divider.hidden=compact;
    _graphics.frame=compact ? CGRectMake(left,top+h*.205,w*.44,row) :
        CGRectMake(left,origin,split-left-w*.02,row);
    _diagnostics.frame=compact ? CGRectOffset(_graphics.frame,w*.47,0) : CGRectOffset(_graphics.frame,0,row);
    _graphics.titleLabel.font=_diagnostics.titleLabel.font=g3TitleFont(MAX(14,u*4.1));
    CGFloat inset=split+w*.045;
    _display.frame=_logs.frame=CGRectMake(inset,origin,right-inset,4*row);
    CGFloat span=right-inset;
    _scene.frame=CGRectMake(0,0,span,row);
    _output.frame=CGRectOffset(_scene.frame,0,row);
    _rate.frame=CGRectOffset(_scene.frame,0,row*2);
    for (NSUInteger i=0;i<_rules.count;i++) _rules[i].frame=CGRectMake(0,row*(i%3+1),span,.5);
    NSUInteger i=0;
    for (UISwitch *control in @[_hud,_performance,_audio]) {
        CGFloat center=(i==0 ? 3.5 : i-.5)*row;
        UILabel *caption=_captions[i++];
        caption.font=[UIFont systemFontOfSize:MIN(23,MAX(14,row*.28)) weight:UIFontWeightMedium];
        caption.frame=CGRectMake(0,center-row/2,span-64,row);
        control.center=CGPointMake(span-control.bounds.size.width/2-12,center);
    }
}
@end

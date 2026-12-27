// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include <mach/mach.h>
#include <sys/resource.h>
#include "GameFPS.h"

// TouchNX 390c2b35 ui/apple/ios/PerformanceOverlay.m (default NX layout):
// metric rows, .45 black, radius 6, monospaced digits 11 Medium, 8/5 insets.
// Scene and drawable metrics in GOW3 come from the native Metal 4 pipeline.
typedef struct {
    double cpu, memoryGiB;
    NSProcessInfoThermalState thermal;
} G3HUDSystemMetrics;

@interface G3HUDSystemSampler : NSObject
@property(nonatomic) BOOL queued; // owned by the UI thread; history below stays on the sampling queue
- (G3HUDSystemMetrics)read;
@end
@implementation G3HUDSystemSampler {
    double _cpuTime,_cpuWall;
}
- (G3HUDSystemMetrics)read {
    G3HUDSystemMetrics result={.cpu=-1,.memoryGiB=-1,.thermal=NSProcessInfo.processInfo.thermalState};
    task_vm_info_data_t vm={0};
    mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&vm,&count)==KERN_SUCCESS &&
        count>=TASK_VM_INFO_REV1_COUNT) result.memoryGiB=vm.phys_footprint/1073741824.0;
    struct rusage usage;
    if (getrusage(RUSAGE_SELF,&usage)==0) {
        double now=CACurrentMediaTime();
        double used=usage.ru_utime.tv_sec+usage.ru_stime.tv_sec+(usage.ru_utime.tv_usec+usage.ru_stime.tv_usec)/1e6;
        // App CPU time as a share of all logical cores, as in TouchNX.
        if (_cpuWall>0 && now>_cpuWall && used>=_cpuTime) {
            NSUInteger cores=MAX(1,NSProcessInfo.processInfo.processorCount);
            result.cpu=fmin(100,100*(used-_cpuTime)/((now-_cpuWall)*cores));
        }
        _cpuTime=used; _cpuWall=now;
    } else _cpuTime=_cpuWall=0;
    return result;
}
@end

static inline NSString *g3HUDResolutionText(G3HUDFrame frame) {
    uint32_t scene=g3HudShortEdge(frame.size), output=g3HudShortEdge(frame.drawableSize);
    if (!scene) return @"--";
    if (!output) return [NSString stringWithFormat:@"%up",scene];
    return [NSString stringWithFormat:@"%up➞%up",scene,output];
}
static inline NSString *g3HUDFPSValue(G3HUDFrame frame) {
    if (!frame.displayPrimary || !isfinite(frame.displayFPS) || frame.displayFPS<0) return @"--";
    if (frame.frameGen && frame.originalFPS>0 && frame.originalFPS<frame.displayFPS)
        return [NSString stringWithFormat:@"%.0f➞%.0f",frame.originalFPS,frame.displayFPS];
    return [NSString stringWithFormat:@"%.1f",frame.displayFPS];
}
static inline NSString *g3HUDFPSText(G3HUDFrame frame) {
    return [g3HUDFPSValue(frame) stringByAppendingString:@" FPS"];
}

@interface G3PerformanceHUDView : UIView
@property(nonatomic) BOOL fpsOnly;
- (void)setFrameSample:(G3HUDFrame)frame system:(G3HUDSystemMetrics)metrics;
@end
@implementation G3PerformanceHUDView {
    UILabel *_metrics;
    NSAttributedString *_thermometer;
    BOOL _chinese;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    _chinese=[NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    self.userInteractionEnabled=NO;
    self.isAccessibilityElement=YES;
    self.accessibilityIdentifier=@"game.performanceOverlay";
    self.backgroundColor=[UIColor colorWithWhite:0 alpha:.45];
    self.layer.cornerRadius=6;
    _metrics=[UILabel new];
    _metrics.textColor=UIColor.whiteColor;
    _metrics.font=[UIFont monospacedDigitSystemFontOfSize:11 weight:UIFontWeightMedium];
    _metrics.textAlignment=NSTextAlignmentLeft;
    _metrics.adjustsFontSizeToFitWidth=YES;
    _metrics.minimumScaleFactor=.85;
    _metrics.numberOfLines=0;
    [self addSubview:_metrics];
    UIImage *image=[UIImage systemImageNamed:@"thermometer.medium"
        withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:11 weight:UIImageSymbolWeightMedium]];
    image=[image imageWithTintColor:UIColor.whiteColor renderingMode:UIImageRenderingModeAlwaysOriginal];
    if (image) {
        NSTextAttachment *attachment=[NSTextAttachment new];
        attachment.image=image;
        attachment.bounds=CGRectMake(0,-2,image.size.width,image.size.height);
        _thermometer=[NSAttributedString attributedStringWithAttachment:attachment];
    }
    return self;
}
- (CGSize)sizeThatFits:(CGSize)size {
    CGSize body=[_metrics sizeThatFits:CGSizeMake(MAX(1,size.width-16),CGFLOAT_MAX)];
    return CGSizeMake(ceil(body.width)+16,ceil(body.height)+10);
}
- (void)layoutSubviews {
    [super layoutSubviews];
    _metrics.frame=CGRectInset(self.bounds,8,5);
}
- (void)setFrameSample:(G3HUDFrame)frame system:(G3HUDSystemMetrics)metrics {
    if (self.fpsOnly) {
        _metrics.text=g3HUDFPSValue(frame);
        self.accessibilityIdentifier=@"game.fpsOverlay";
        self.accessibilityLabel=g3HUDFPSText(frame);
        return;
    }
    self.accessibilityIdentifier=@"game.performanceOverlay";
    const NSInteger state=MIN(3,MAX(0,(NSInteger)metrics.thermal));
    NSString *thermal=(_chinese ? @[@"正常",@"温热",@"过热",@"严重过热"]
        : @[@"Normal",@"Thermal warm",@"Overheated",@"Critical"])[state];
    NSString *resolution=g3HUDResolutionText(frame), *fps=g3HUDFPSText(frame);
    NSString *cpu=metrics.cpu>=0 ? [NSString stringWithFormat:@"%.0f%%",metrics.cpu] : @"--";
    NSString *memory=metrics.memoryGiB>=0 ? [NSString stringWithFormat:@"%.2f GB",metrics.memoryGiB] : @"--";
    NSString *load=frame.gpu.load>=0 ? [NSString stringWithFormat:@"%.0f%%",frame.gpu.load] : @"--";
    NSString *slow=frame.slowPercent>=0 ? [NSString stringWithFormat:@"%.1f%%",frame.slowPercent] : @"--";
    NSString *flow=frame.gpu.flowMS>0 ? [NSString stringWithFormat:@"%.2f ms",frame.gpu.flowMS] : @"--";
    NSString *draw=frame.gpu.drawMS>0 ? [NSString stringWithFormat:@"%.2f ms",frame.gpu.drawMS] : @"--";
    NSString *thermalRow=[@" " stringByAppendingString:thermal];
    NSMutableArray *rows=[NSMutableArray arrayWithObjects:thermalRow,fps,nil];
    if (frame.frameGen) {
        NSString *rates=frame.renderRate>=0 && frame.generatedRate>=0 ?
            [NSString stringWithFormat:_chinese ? @"绘制 %.1f · 补 %.1f" : @"Draw %.1f · Gen %.1f",
                frame.renderRate,frame.generatedRate] : (_chinese ? @"绘制 -- · 补 --" : @"Draw -- · Gen --");
        [rows addObject:rates];
    }
    [rows addObject:[NSString stringWithFormat:@"%@ %@",_chinese ? @"慢帧" : @"Slow frames",slow]];
    NSUInteger resolutionRow=rows.count;
    [rows addObject:resolution];
    [rows addObject:[NSString stringWithFormat:@"CPU %@  GPU %@",cpu,load]];
    [rows addObject:[NSString stringWithFormat:@"%@ %@",_chinese ? @"内存" : @"MEM",memory]];
    [rows addObject:[NSString stringWithFormat:@"%@ %@",_chinese ? @"补帧" : @"Frame gen",flow]];
    [rows addObject:[@"GPU " stringByAppendingString:draw]];
    NSMutableAttributedString *text=[NSMutableAttributedString new];
    [text appendAttributedString:_thermometer ?: [[NSAttributedString alloc] initWithString:@""]];
    NSUInteger titleStart=text.length;
    [text appendAttributedString:[[NSAttributedString alloc] initWithString:[rows componentsJoinedByString:@"\n"]]];
    if (state>=NSProcessInfoThermalStateFair) {
        UIColor *color=state>=NSProcessInfoThermalStateSerious ? UIColor.systemRedColor : UIColor.systemOrangeColor;
        [text addAttribute:NSForegroundColorAttributeName value:color range:NSMakeRange(titleStart,thermalRow.length)];
    }
    _metrics.attributedText=text;
    NSString *internal=frame.size ? [NSString stringWithFormat:@"%u×%u",(uint32_t)(frame.size>>32),(uint32_t)frame.size] : @"--";
    NSString *output=frame.drawableSize ? [NSString stringWithFormat:@"%u×%u",(uint32_t)(frame.drawableSize>>32),(uint32_t)frame.drawableSize] : @"--";
    rows[0]=thermal;
    rows[resolutionRow]=[NSString stringWithFormat:_chinese ?
        @"渲染分辨率 %@, 输出分辨率 %@" : @"Render resolution %@, Drawable resolution %@",internal,output];
    self.accessibilityLabel=[rows componentsJoinedByString:@", "];
}
@end

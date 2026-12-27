// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import "TextureTrace.h"

#if TARGET_OS_IOS
static inline NSURL *g3TraceReportURL(void) {
    NSURL *root=[NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    return [root URLByAppendingPathComponent:@"TextureTrace.json"];
}
#else
NSURL *g3TraceReportURL(void);
#endif

static inline NSString *g3TraceLabel(G3TraceState state) {
    switch (state) {
        case G3TraceOff: return @"关闭";
        case G3TraceRecording: return @"记录中";
        case G3TraceRequested: return @"等待下一帧";
        case G3TraceCapturing: return @"正在比对";
        case G3TraceSaved: return @"报告已保存";
        case G3TraceEmpty: return @"没有可比对的材质";
        case G3TraceFailed: return @"导出失败";
        case G3TraceExpired: return @"记录已超时";
    }
}
static NSString *const g3TraceHelp=@"读档或进入场景前开始记录。两分钟内看到异常时抓取一帧，可能短暂停顿。绑定失败时自动记录出错的纹理槽。新报告会覆盖上一次。";

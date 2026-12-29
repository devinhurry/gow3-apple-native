// SPDX-License-Identifier: GPL-2.0-or-later
// Run with simctl spawn on an iOS simulator. No game or Metal device needed.
#define G3_PLAY_ASPECT 1
#import "../packaging/ios/QuickMenu.h"
#include <assert.h>

_Atomic unsigned g3PlayCheats;

static UIButton *findButton(G3QuickPanel *panel, NSString *label) {
    for (UIView *item in panel.rows.arrangedSubviews)
        if ([item isKindOfClass:UIButton.class] && [item.accessibilityLabel isEqual:label])
            return (UIButton *)item;
    abort();
}

// A simctl command-line test has no UIApplication to dispatch UIControl actions.
static void trigger(UIControl *sender, UIControlEvents event) {
    id target=sender.allTargets.anyObject;
    NSArray *actions=[sender actionsForTarget:target forControlEvent:event];
    assert(actions.count==1);
    SEL action=NSSelectorFromString(actions.firstObject);
    NSMethodSignature *signature=[target methodSignatureForSelector:action];
    NSInvocation *call=[NSInvocation invocationWithMethodSignature:signature];
    call.selector=action;
    if (signature.numberOfArguments==3) [call setArgument:&sender atIndex:2];
    [call invokeWithTarget:target];
}

int main(void) {
    @autoreleasepool {
        UIViewController *owner=[UIViewController new];
        owner.view.frame=CGRectMake(0,0,844,390);
        G3QuickMenu *menu=[[G3QuickMenu alloc] initWithOwner:owner pad:nil];
        G3QuickPanel *panel=[G3QuickPanel new];
        [panel loadViewIfNeeded];
        [menu setValue:panel forKey:@"panel"];
        [menu reload];
        assert(atomic_load(&g3PlayCheats)==0);
        trigger(findButton(panel,@"金手指"),UIControlEventTouchUpInside);
        assert(panel.page==G3QuickCheats);
        unsigned count=0;
        for (UIView *row in panel.rows.arrangedSubviews) {
            if (![row isKindOfClass:UIStackView.class]) continue;
            UISwitch *toggle=(UISwitch *)[(UIStackView *)row arrangedSubviews].lastObject;
            assert([toggle isKindOfClass:UISwitch.class] && !toggle.on);
            assert(toggle.tag==count && [toggle.accessibilityLabel isEqual:g3CheatNames[count]]);
            toggle.on=YES;
            trigger(toggle,UIControlEventValueChanged);
            assert(atomic_load(&g3PlayCheats)==(1u<<(count+1))-1);
            ++count;
        }
        assert(count==7 && count==G3CheatCount);
        trigger(findButton(panel,@"返回快捷菜单"),UIControlEventTouchUpInside);
        UIButton *root=findButton(panel,@"金手指");
        assert([root.accessibilityValue isEqual:@"已开 7 项"]);
        trigger(root,UIControlEventTouchUpInside);
        trigger(findButton(panel,@"全部关闭"),UIControlEventTouchUpInside);
        assert(atomic_load(&g3PlayCheats)==0);
        trigger(findButton(panel,@"返回快捷菜单"),UIControlEventTouchUpInside);
        assert([findButton(panel,@"金手指").accessibilityValue isEqual:@"关闭"]);
        puts("Quick menu: seven switches, session state, back and reset OK");
        trigger(findButton(panel,@"纹理溯源"),UIControlEventTouchUpInside);
        assert(panel.page==G3QuickTrace && g3TraceState()==G3TraceOff);
        trigger(findButton(panel,@"抓取下一帧"),UIControlEventTouchUpInside);
        assert(g3TraceClaim());
        g3TraceFinish(G3TraceSaved);
        [menu reload];
        trigger(findButton(panel,@"开始记录"),UIControlEventTouchUpInside);
        assert(g3TraceState()==G3TraceRecording);
        [menu reload];
        trigger(findButton(panel,@"停止记录"),UIControlEventTouchUpInside);
        assert(g3TraceState()==G3TraceOff);
        trigger(findButton(panel,@"开始记录"),UIControlEventTouchUpInside);
        [menu reload];
        trigger(findButton(panel,@"抓取下一帧"),UIControlEventTouchUpInside);
        assert(g3TraceClaim());
        g3TraceFinish(G3TraceSaved);
        trigger(findButton(panel,@"返回快捷菜单"),UIControlEventTouchUpInside);
        assert([findButton(panel,@"纹理溯源").accessibilityValue isEqual:@"报告已保存"]);
        puts("Quick menu: texture record, stop, capture, result OK");
    }
}

// SPDX-License-Identifier: GPL-2.0-or-later
// Included by App.m only. Reports must contain only fixed host messages and typed fields.
#import <UIKit/UIKit.h>
@interface G3Issue : NSObject
@property(nonatomic,copy) NSString *text;
@property(nonatomic,copy) dispatch_block_t continuation;
+ (instancetype)stopped:(NSString *)text;
+ (instancetype)safeToSkip:(NSString *)text continuation:(dispatch_block_t)continuation;
@end
@implementation G3Issue
+ (instancetype)stopped:(NSString *)text { G3Issue *i=[self new]; i.text=text; return i; }
+ (instancetype)safeToSkip:(NSString *)text continuation:(dispatch_block_t)continuation {
    G3Issue *i=[self stopped:text]; i.continuation=continuation; return i;
}
@end

// UIKit owns all visual styling and dismissal.
@interface G3IssuePresenter : NSObject
@property(nonatomic,weak) UIViewController *owner;
- (void)pump;
- (void)offer:(G3Issue *)issue;
- (void)beginAttempt;
@end
@implementation G3IssuePresenter {
    G3Issue *_pending, *_shown;
    UIAlertController *_alert;
    NSString *_lastTerminal, *_feedback;
    NSURL *_file;
    BOOL _waiting;
}
- (void)beginAttempt { _lastTerminal=nil; }
- (void)exportIssue:(G3Issue *)issue {
    NSURL *docs=[NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *dir=[docs URLByAppendingPathComponent:@"ErrorReports" isDirectory:YES];
    if(!docs || ![NSFileManager.defaultManager createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil]) {
        _feedback=@"无法导出，请复制错误。"; return;
    }
    if(!_file) _file=[dir URLByAppendingPathComponent:[NSString stringWithFormat:@"GOW3-%@.txt",NSUUID.UUID.UUIDString]];
    _feedback=[issue.text writeToURL:_file atomically:YES encoding:NSUTF8StringEncoding error:nil]
        ? @"已导出到「文件」→ 游戏目录 → ErrorReports" : @"无法导出，请复制错误。";
}
- (void)finish:(G3Issue *)issue action:(unsigned)action {
    if(_shown!=issue) return;
    // The current alert is dismissing itself. Never present a replacement until
    // UIKit clears the presenting controller. Copy/export stay available afterwards.
    _shown=nil; _alert=nil;
    dispatch_block_t resume=nil;
    if(action==1 || action==2) {
        if(action==1){ UIPasteboard.generalPasteboard.string=issue.text; _feedback=@"已复制错误"; }
        else [self exportIssue:issue];
        _pending=issue;
    } else {
        if(action==3 && !_lastTerminal) resume=issue.continuation;
        issue.continuation=nil;
    }
    if(resume) resume();
    [self pump];
}
- (void)pump {
    NSAssert(NSThread.isMainThread,@"Error UI on main only");
    UIViewController *owner=self.owner;
    if(!_pending || _alert || !owner.viewIfLoaded.window || owner.view.window.windowScene.activationState!=UISceneActivationStateForegroundActive) return;
    if(owner.presentedViewController || owner.transitionCoordinator) {
        if(!_waiting) {
            _waiting=YES; __weak G3IssuePresenter *weak=self;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
                G3IssuePresenter *p=weak; if(p){p->_waiting=NO; [p pump];}
            });
        }
        return;
    }
    G3Issue *issue=_pending; _shown=issue; _pending=nil;
    NSString *message=issue.text;
    if(message.length>250) {
        NSUInteger end=[message rangeOfComposedCharacterSequenceAtIndex:249].location;
        message=[[message substringToIndex:end] stringByAppendingString:@"…"];
    }
    if(_feedback) message=[message stringByAppendingFormat:@"\n\n%@",_feedback];
    _alert=[UIAlertController alertControllerWithTitle:issue.continuation ? @"游戏出错" : @"游戏无法继续"
                                        message:message preferredStyle:UIAlertControllerStyleAlert];
    __weak G3IssuePresenter *weak=self;
    [_alert addAction:[UIAlertAction actionWithTitle:@"复制错误" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a){ [weak finish:issue action:1]; }]];
    [_alert addAction:[UIAlertAction actionWithTitle:@"导出错误" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a){ [weak finish:issue action:2]; }]];
    if(issue.continuation) [_alert addAction:[UIAlertAction actionWithTitle:@"继续" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a){ [weak finish:issue action:3]; }]];
    [_alert addAction:[UIAlertAction actionWithTitle:@"关闭" style:UIAlertActionStyleCancel handler:^(UIAlertAction *a){ [weak finish:issue action:0]; }]];
    [owner presentViewController:_alert animated:YES completion:nil];
}
- (void)offer:(G3Issue *)issue {
    NSAssert(NSThread.isMainThread,@"Error UI on main only");
    if(!issue.continuation){
        if([_lastTerminal isEqual:issue.text]) return;
        _lastTerminal=issue.text;
        if(_shown.continuation) {
            _shown.continuation=nil; _shown=nil;
            UIAlertController *old=_alert; _alert=nil;
            [old dismissViewControllerAnimated:NO completion:nil];
        }
    } else if (_lastTerminal || _pending || _alert) return;
    _file=nil; _feedback=nil; _pending=issue; [self pump];
}
@end

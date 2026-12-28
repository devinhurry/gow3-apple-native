// SPDX-License-Identifier: GPL-2.0-or-later
// Included by App.m only. Reports must contain only fixed host messages and typed fields.
#import <UIKit/UIKit.h>
@interface G3Issue : NSObject
@property(nonatomic,copy) NSString *text;
@property(nonatomic,copy) NSString *runtimeTitle;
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

// Runtime stops can follow a failed Metal allocation. Even a title-only
// UIAlertController can abort in UIKit's data detector during layout.
// Use plain controls in the existing view and keep the report offscreen.
@interface G3StopPanel : UIView
@property(nonatomic,readonly) UILabel *summary;
@property(nonatomic,readonly) UIButton *reportCopyButton, *exportButton, *closeButton;
- (instancetype)initWithTitle:(NSString *)title action:(void (^)(unsigned))action;
@end
@implementation G3StopPanel
- (instancetype)initWithTitle:(NSString *)title action:(void (^)(unsigned))action {
    if (!(self=[super initWithFrame:CGRectZero])) return nil;
    self.backgroundColor=[UIColor.blackColor colorWithAlphaComponent:0.6];
    self.accessibilityViewIsModal=YES;
    self.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
    _summary=[UILabel new];
    _summary.text=title;
    _summary.numberOfLines=0;
    _summary.textAlignment=NSTextAlignmentCenter;
    _summary.font=[UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
    _summary.accessibilityTraits=UIAccessibilityTraitHeader;
    UIButton *(^button)(NSString *,unsigned)=^UIButton *(NSString *label,unsigned code) {
        UIButton *b=[UIButton buttonWithType:UIButtonTypeSystem];
        [b setTitle:label forState:UIControlStateNormal];
        [b addAction:[UIAction actionWithHandler:^(UIAction *sender){ action(code); }]
             forControlEvents:UIControlEventTouchUpInside];
        [b.heightAnchor constraintGreaterThanOrEqualToConstant:44].active=YES;
        return b;
    };
    _reportCopyButton=button(@"复制错误",1);
    _exportButton=button(@"导出错误",2);
    _closeButton=button(@"关闭",0);
    UIStackView *card=[[UIStackView alloc] initWithArrangedSubviews:@[_summary,_reportCopyButton,_exportButton,_closeButton]];
    card.axis=UILayoutConstraintAxisVertical;
    card.backgroundColor=UIColor.secondarySystemBackgroundColor;
    card.layer.cornerRadius=18;
    card.layoutMargins=UIEdgeInsetsMake(20,16,8,16);
    card.layoutMarginsRelativeArrangement=YES;
    [card setCustomSpacing:12 afterView:_summary];
    card.translatesAutoresizingMaskIntoConstraints=NO;
    [self addSubview:card];
    [NSLayoutConstraint activateConstraints:@[
        [card.centerXAnchor constraintEqualToAnchor:self.centerXAnchor],
        [card.centerYAnchor constraintEqualToAnchor:self.centerYAnchor],
        [card.widthAnchor constraintEqualToConstant:280]
    ]];
    return self;
}
@end

@interface G3IssuePresenter : NSObject
@property(nonatomic,weak) UIViewController *owner;
- (void)pump;
- (void)offer:(G3Issue *)issue;
- (void)beginAttempt;
@end
@implementation G3IssuePresenter {
    G3Issue *_pending, *_shown;
    UIAlertController *_alert;
    G3StopPanel *_stopPanel;
    NSString *_lastTerminal, *_feedback;
    G3Issue *_share;
    __weak UIActivityViewController *_shareSheet;
    BOOL _waiting;
}
- (void)beginAttempt { _lastTerminal=nil; }
- (void)shareIssue:(G3Issue *)issue from:(UIViewController *)owner {
    NSURL *dir=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *file=[dir URLByAppendingPathComponent:@"GOW3-error.txt"];
    NSFileManager *fm=NSFileManager.defaultManager;
    if(![fm createDirectoryAtURL:dir withIntermediateDirectories:NO attributes:nil error:nil]) {
        _feedback=@"无法导出，请复制错误。"; _pending=issue; [self pump]; return;
    }
    if(![issue.text writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:nil]) {
        [fm removeItemAtURL:dir error:nil];
        _feedback=@"无法导出，请复制错误。"; _pending=issue; [self pump]; return;
    }
    UIActivityViewController *sheet=[[UIActivityViewController alloc] initWithActivityItems:@[file] applicationActivities:nil];
    sheet.popoverPresentationController.sourceView=owner.view;
    CGRect bounds=owner.view.bounds;
    sheet.popoverPresentationController.sourceRect=CGRectMake(CGRectGetMidX(bounds),CGRectGetMidY(bounds),1,1);
    sheet.popoverPresentationController.permittedArrowDirections=0;
    __weak G3IssuePresenter *weak=self;
    sheet.completionWithItemsHandler=^(UIActivityType activity,BOOL complete,NSArray *items,NSError *error) {
        [fm removeItemAtURL:dir error:nil];
        dispatch_async(dispatch_get_main_queue(), ^{
            G3IssuePresenter *p=weak;
            if(!p)return;
            p->_shareSheet=nil;
            if(!p->_pending && (!p->_lastTerminal || [p->_lastTerminal isEqual:issue.text])) {
                p->_pending=issue;
                if(error) p->_feedback=@"无法导出，请复制错误。";
            }
            [p pump];
        });
    };
    _shareSheet=sheet;
    [owner presentViewController:sheet animated:YES completion:nil];
}
- (void)finish:(G3Issue *)issue action:(unsigned)action {
    if(_shown!=issue) return;
    [_stopPanel removeFromSuperview];
    _stopPanel=nil;
    // The current alert is dismissing itself. Never present a replacement until
    // UIKit clears the presenting controller. Copy/export stay available afterwards.
    _shown=nil; _alert=nil;
    dispatch_block_t resume=nil;
    if(action==1 || action==2) {
        if(action==1){ UIPasteboard.generalPasteboard.string=issue.text; _feedback=@"已复制错误"; }
        if(action==1) _pending=issue;
        else _share=issue;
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
    if((!_pending && !_share) || _shown || _shareSheet || !owner.viewIfLoaded.window || owner.view.window.windowScene.activationState!=UISceneActivationStateForegroundActive) return;
    if(owner.presentedViewController || owner.transitionCoordinator) {
        if(!_waiting) {
            _waiting=YES; __weak G3IssuePresenter *weak=self;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
                G3IssuePresenter *p=weak; if(p){p->_waiting=NO; [p pump];}
            });
        }
        return;
    }
    if(_share) { G3Issue *issue=_share; _share=nil; [self shareIssue:issue from:owner]; return; }
    G3Issue *issue=_pending; _shown=issue; _pending=nil;
    __weak G3IssuePresenter *weak=self;
    if(issue.runtimeTitle) {
        NSString *title=_feedback ? [issue.runtimeTitle stringByAppendingFormat:@"\n%@",_feedback] : issue.runtimeTitle;
        _stopPanel=[[G3StopPanel alloc] initWithTitle:title action:^(unsigned action) {
            [weak finish:issue action:action];
        }];
        _stopPanel.frame=owner.view.bounds;
        [owner.view addSubview:_stopPanel];
        return;
    }
    NSString *title=issue.continuation ? @"游戏出错" : @"游戏无法继续";
    NSString *message=issue.text;
    if(message.length>250) {
        NSUInteger end=[message rangeOfComposedCharacterSequenceAtIndex:249].location;
        message=[[message substringToIndex:end] stringByAppendingString:@"…"];
    }
    if(_feedback) message=[message stringByAppendingFormat:@"\n\n%@",_feedback];
    _alert=[UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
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
    } else if (_lastTerminal || _pending || _shown) return;
    _share=nil; _feedback=nil; _pending=issue; [self pump];
}
@end

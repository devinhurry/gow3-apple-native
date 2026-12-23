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

@interface G3ErrorPanel : UIViewController
@property(nonatomic,strong) G3Issue *issue;
@property(nonatomic,copy) dispatch_block_t finished;
@end
@implementation G3ErrorPanel {
    NSURL *_file;
    UILabel *_feedback;
    UIButton *_continueButton;
}
- (void)setIssue:(G3Issue *)issue {
    if(_issue!=issue) _file=nil;
    _issue=issue;
}
- (UIButton *)button:(NSString *)title action:(SEL)action {
    UIButton *b=[UIButton buttonWithType:UIButtonTypeSystem];
    [b setTitle:title forState:UIControlStateNormal]; [b addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [b.heightAnchor constraintGreaterThanOrEqualToConstant:44].active=YES; return b;
}
- (void)viewDidLoad {
    [super viewDidLoad]; self.modalInPresentation=YES;
    self.view.backgroundColor=UIColor.systemBackgroundColor;
    UILabel *title=[UILabel new]; title.font=[UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
    title.text=self.issue.continuation ? @"可跳过此错误" : @"遇到错误，无法继续";
    UITextView *message=[UITextView new]; message.editable=NO; message.text=self.issue.text;
    message.font=[UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    _feedback=[UILabel new]; _feedback.textAlignment=NSTextAlignmentCenter;
    UIStackView *actions=[[UIStackView alloc] initWithArrangedSubviews:@[[self button:@"复制错误" action:@selector(copyError)], [self button:@"导出错误文件" action:@selector(exportError)]]];
    actions.distribution=UIStackViewDistributionFillEqually;
    UIStackView *stack=[[UIStackView alloc] initWithArrangedSubviews:@[title,message,_feedback,actions]];
    stack.axis=UILayoutConstraintAxisVertical; stack.spacing=4;
    if(self.issue.continuation) { _continueButton=[self button:@"跳过并继续" action:@selector(continueOnce)]; [stack addArrangedSubview:_continueButton]; }
    else [stack addArrangedSubview:[self button:@"关闭提示" action:@selector(close)]];
    [self.view addSubview:stack]; stack.translatesAutoresizingMaskIntoConstraints=NO;
    UILayoutGuide *g=self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[[stack.topAnchor constraintEqualToAnchor:g.topAnchor constant:8],[stack.bottomAnchor constraintEqualToAnchor:g.bottomAnchor constant:-8],[stack.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:16],[stack.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-16]]];
}
- (void)copyError { UIPasteboard.generalPasteboard.string=self.issue.text; _feedback.text=@"错误信息已复制"; }
- (void)exportError {
    // Documents is exposed by UIFileSharingEnabled + LSSupportsOpeningDocumentsInPlace.
    // Only an explicit tap writes a report. Identical filenames never overwrite other sessions.
    if(!_file) {
        NSURL *docs=[NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
        NSURL *dir=[docs URLByAppendingPathComponent:@"ErrorReports" isDirectory:YES];
        if(!docs || ![NSFileManager.defaultManager createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil]) { _feedback.text=@"无法创建报告，请复制错误信息。"; return; }
        NSString *name=[NSString stringWithFormat:@"GOW3-%@.txt",NSUUID.UUID.UUIDString];
        _file=[dir URLByAppendingPathComponent:name];
    }
    if(![self.issue.text writeToURL:_file atomically:YES encoding:NSUTF8StringEncoding error:nil]) { _feedback.text=@"写入失败，请复制错误信息。"; return; }
    _feedback.numberOfLines=0;
    _feedback.text=[@"已导出到「文件」→ 游戏目录 → ErrorReports/\n" stringByAppendingString:_file.lastPathComponent];
}
- (BOOL)takeFinish:(dispatch_block_t)after {
    if(!self.finished) return NO;
    dispatch_block_t done=self.finished; self.finished=nil;
    [self dismissViewControllerAnimated:YES completion:^{ done(); if(after) after(); }]; return YES;
}
- (void)close { [self takeFinish:nil]; }
- (void)continueOnce {
    if(!self.issue.continuation) return;
    G3Issue *original=self.issue;
    [self takeFinish:^{ dispatch_block_t resume=original.continuation; original.continuation=nil; if(resume) resume(); }];
}
@end


// UI-only coordinator. App lifecycle callbacks call pump on appearance/activation;
// it never resumes the guest based on a guessed error name.
@interface G3IssuePresenter : NSObject
@property(nonatomic,weak) UIViewController *owner;
- (void)pump;
- (void)offer:(G3Issue *)issue;
- (void)beginAttempt;
@end
@implementation G3IssuePresenter {
    G3Issue *_pending;
    G3ErrorPanel *_panel;
    NSString *_lastTerminal;
    BOOL _waiting;
}
- (void)beginAttempt { _lastTerminal=nil; }
- (void)pump {
    NSAssert(NSThread.isMainThread,@"Error UI on main only");
    UIViewController *owner=self.owner;
    if(!_pending || _panel || !owner.viewIfLoaded.window || owner.view.window.windowScene.activationState!=UISceneActivationStateForegroundActive) return;
    if(owner.presentedViewController || owner.transitionCoordinator) {
        if(!_waiting) {
            _waiting=YES; __weak G3IssuePresenter *weak=self;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
                G3IssuePresenter *p=weak; if(p){p->_waiting=NO; [p pump];}
            });
        }
        return;
    }
    G3ErrorPanel *panel=[G3ErrorPanel new]; panel.issue=_pending; _pending=nil;
    _panel=panel; panel.modalPresentationStyle=UIModalPresentationFormSheet;
    __weak G3IssuePresenter *weak=self;
    panel.finished=^{ G3IssuePresenter *p=weak; if(p){p->_panel=nil; [p pump];} };
    [owner presentViewController:panel animated:YES completion:nil];
}
- (void)offer:(G3Issue *)issue {
    NSAssert(NSThread.isMainThread,@"Error UI on main only");
    if(!issue.continuation){
        if([_lastTerminal isEqual:issue.text]) return;
        _lastTerminal=issue.text;
        if(_panel.issue.continuation) {
            _panel.issue.continuation=nil; _panel.issue=issue;
            // Invalidate stale actions before showing a terminal error.
            if(_panel.isViewLoaded) { _panel.view=nil; [_panel loadViewIfNeeded]; }
            if(!_panel.isBeingDismissed) return;
        }
    } else if (_lastTerminal || _pending || _panel) return;
    _pending=issue; [self pump];
}
@end

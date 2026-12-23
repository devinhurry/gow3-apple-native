// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone UIKit integration fixture; never linked into the game.
#import "ErrorPanel.h"
#define MUST(x) do { if(!(x)){ NSLog(@"FAIL line %d",__LINE__); abort(); } } while(0)
static void later(double dt,dispatch_block_t b){dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(dt*NSEC_PER_SEC)),dispatch_get_main_queue(),b);}
static UIButton *button(UIView *v,NSString *label) {
    if([v isKindOfClass:UIButton.class] && [[(UIButton *)v currentTitle] isEqual:label]) return (UIButton *)v;
    for(UIView *child in v.subviews){UIButton *match=button(child,label); if(match)return match;} return nil;
}
@interface FixtureScene:UIResponder<UIWindowSceneDelegate>
@property(nonatomic,strong) UIWindow *window;
@property(nonatomic,strong) G3IssuePresenter *presenter;
@end
@implementation FixtureScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    self.window=[[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    UIViewController *root=[UIViewController new]; self.window.rootViewController=root;
    self.presenter=[G3IssuePresenter new]; self.presenter.owner=root; [self.window makeKeyAndVisible];
    // Offered before the scene is active: no attempt to present yet.
    [self.presenter offer:[G3Issue stopped:@"片元着色器缺失 · eee"]];
    MUST(!root.presentedViewController);
}
- (void)sceneDidBecomeActive:(UIScene *)scene {
    static BOOL once; if(once)return; once=YES;
    UIViewController *root=self.window.rootViewController,*cover=[UIViewController new];
    G3IssuePresenter *p=self.presenter;
    [root presentViewController:cover animated:NO completion:^{
        [p pump]; MUST(root.presentedViewController==cover);
        [cover dismissViewControllerAnimated:NO completion:nil];
        later(1,^{
            G3ErrorPanel *panel=(id)root.presentedViewController; MUST([panel isKindOfClass:G3ErrorPanel.class]);
            MUST(!button(panel.view,@"跳过并继续"));
            [button(panel.view,@"复制错误") sendActionsForControlEvents:UIControlEventTouchUpInside];
            MUST([UIPasteboard.generalPasteboard.string isEqual:panel.issue.text]);
            [button(panel.view,@"导出错误文件") sendActionsForControlEvents:UIControlEventTouchUpInside];
            NSURL *file=[panel valueForKey:@"file"];
            MUST([file.URLByDeletingLastPathComponent.lastPathComponent isEqual:@"ErrorReports"]);
            MUST([[NSString stringWithContentsOfURL:file encoding:NSUTF8StringEncoding error:nil] isEqual:panel.issue.text]);
            [p offer:[G3Issue stopped:panel.issue.text]]; MUST(root.presentedViewController==panel);
            later(0.1,^{
                [button(panel.view,@"关闭提示") sendActionsForControlEvents:UIControlEventTouchUpInside];
                later(1,^{
                    MUST(!root.presentedViewController); [p beginAttempt]; __block int ran=0;
                    [p offer:[G3Issue safeToSkip:@"fixture only" continuation:^{ran++;}]];
                    later(1,^{G3ErrorPanel *recover=(id)root.presentedViewController;
                        UIButton *go=button(recover.view,@"跳过并继续"); MUST(go);
                        [go sendActionsForControlEvents:UIControlEventTouchUpInside];
                        [go sendActionsForControlEvents:UIControlEventTouchUpInside];
                        later(1,^{MUST(ran==1 && !root.presentedViewController);
                            [p offer:[G3Issue safeToSkip:@"fixture 2" continuation:^{ran++;}]];
                            later(1,^{
                                G3ErrorPanel *interrupted=(id)root.presentedViewController;
                                UIButton *stale=button(interrupted.view,@"跳过并继续");
                                MUST(stale);
                                [p offer:[G3Issue stopped:@"test terminal"]];
                                MUST(!button(interrupted.view,@"跳过并继续"));
                                [stale sendActionsForControlEvents:UIControlEventTouchUpInside];
                                MUST(ran==1 && root.presentedViewController==interrupted);
                                NSString *path=[NSHomeDirectory() stringByAppendingPathComponent:@"Documents/ui-result.txt"];
                                MUST([@"PASS 2" writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil]);
                            });
                        });
                    });
                });
            });
        });
    }];
}
@end
@interface FixtureApp:UIResponder<UIApplicationDelegate>
@end
@implementation FixtureApp
- (UISceneConfiguration *)application:(UIApplication *)app configurationForConnectingSceneSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o {
    UISceneConfiguration *c=[[UISceneConfiguration alloc] initWithName:nil sessionRole:s.role]; c.delegateClass=FixtureScene.class; return c;
}
@end
int main(int argc,char **argv){@autoreleasepool{return UIApplicationMain(argc,argv,nil,NSStringFromClass(FixtureApp.class));}}

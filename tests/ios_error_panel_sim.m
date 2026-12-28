// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone UIKit integration fixture; never linked into the game.
#import "ErrorPanel.h"
#define MUST(x) do { if(!(x)){ NSLog(@"FAIL line %d",__LINE__); abort(); } } while(0)
static NSString *const reportFixture=@"GOW3 iOS · Build 13\n阶段：游戏运行\n原因：Metal 4 indexed triangles\nfragment: 3ea8243dc299f63d (layout-rejected)\nindexed-bind: variant=0 op=texture-type binding=4 expected=3 actual=2 location=Geometry.inc:404";
static void later(double dt,dispatch_block_t b){dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(dt*NSEC_PER_SEC)),dispatch_get_main_queue(),b);}
@interface G3IssuePresenter (Fixture)
- (void)finish:(G3Issue *)issue action:(unsigned)action;
@end
// A cold share service may take several seconds to attach its view.
static void whenShareVisible(G3IssuePresenter *presenter, unsigned attempts, dispatch_block_t check) {
    UIActivityViewController *sheet=[presenter valueForKey:@"shareSheet"];
    if (sheet.viewIfLoaded.window) { check(); return; }
    MUST(attempts>0);
    later(0.1,^{ whenShareVisible(presenter,attempts-1,check); });
}
static UIAlertAction *action(UIAlertController *alert, NSString *label) {
    for(UIAlertAction *a in alert.actions) if([a.title isEqual:label]) return a;
    return nil;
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
    G3Issue *issue=[G3Issue stopped:reportFixture];
    issue.runtimeTitle=@"游戏已停止，绘制三角形失败";
    [self.presenter offer:issue];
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
            UIAlertController *alert=(id)root.presentedViewController;
            MUST([alert isKindOfClass:UIAlertController.class] && alert.preferredStyle==UIAlertControllerStyleAlert);
            MUST(!action(alert,@"继续") && action(alert,@"关闭").style==UIAlertActionStyleCancel);
            MUST(action(alert,@"复制错误") && action(alert,@"导出错误"));
            G3Issue *issue=[p valueForKey:@"shown"];
            MUST(!alert.message && [alert.title isEqual:issue.runtimeTitle] && [issue.text isEqual:reportFixture]);
            [p offer:[G3Issue stopped:issue.text]]; MUST(root.presentedViewController==alert);
            [alert dismissViewControllerAnimated:NO completion:^{
                [p finish:issue action:1];
                MUST([UIPasteboard.generalPasteboard.string isEqual:issue.text]);
                later(1,^{
                    UIAlertController *copy=(id)root.presentedViewController;
                    MUST(!copy.message && [copy.title containsString:@"已复制错误"]);
                    [copy dismissViewControllerAnimated:NO completion:^{
                        [p finish:issue action:2];
                        whenShareVisible(p,300,^{
                        UIActivityViewController *sheet=[p valueForKey:@"shareSheet"];
                        MUST([sheet isKindOfClass:UIActivityViewController.class] && sheet.viewIfLoaded.window);
                        NSArray *dirs=[NSFileManager.defaultManager contentsOfDirectoryAtURL:[NSURL fileURLWithPath:NSTemporaryDirectory()] includingPropertiesForKeys:nil options:0 error:nil];
                        NSURL *found=nil;
                        for(NSURL *dir in dirs) {
                            NSURL *file=[dir URLByAppendingPathComponent:@"GOW3-error.txt"];
                            if([[NSString stringWithContentsOfURL:file encoding:NSUTF8StringEncoding error:nil] isEqual:issue.text]) found=file;
                        }
                        MUST(found);
                        // Exercise the public completion callback without choosing a share destination.
                        MUST(sheet.completionWithItemsHandler);
                        sheet.completionWithItemsHandler(nil,NO,nil,nil);
                        MUST(![NSFileManager.defaultManager fileExistsAtPath:found.path]);
                        NSString *path=[NSHomeDirectory() stringByAppendingPathComponent:@"Documents/ui-result.txt"];
                        MUST([@"PASS native alert" writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil]);
                        });
                    }];
                });
            }];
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

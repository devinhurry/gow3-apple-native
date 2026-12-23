// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "Bootstrap.h"
#import "Volumes.h"
#import "Screen.h"

static UIColor *gold(void) {
    return [UIColor colorWithRed:0.94 green:0.75 blue:0.46 alpha:1];
}

static UILabel *label(NSString *text, CGFloat size, UIFontWeight weight, UIColor *color) {
    UILabel *view = [UILabel new];
    view.text = text;
    view.numberOfLines = 0;
    view.textColor = color;
    view.font = [UIFont systemFontOfSize:size weight:weight];
    return view;
}

static NSURL *directory(NSSearchPathDirectory location) {
    return [NSFileManager.defaultManager URLsForDirectory:location inDomains:NSUserDomainMask].firstObject;
}

static void logStage(NSString *stage, NSString *detail) {
    NSURL *url = [directory(NSCachesDirectory) URLByAppendingPathComponent:@"bootstrap.json"];
    NSData *data = [NSJSONSerialization dataWithJSONObject:@{@"stage":stage, @"detail":detail}
                                                   options:0 error:nil];
    [data writeToURL:url atomically:YES];
    NSLog(@"GOW3 %@ %@", stage, detail);
}

@interface G3Controller : UIViewController <UIDocumentPickerDelegate>
@end

@implementation G3Controller {
    G3Screen *_screen;
    MTKView *_art;
    UIStackView *_stack;
    UILabel *_status, *_info, *_rom, *_shaders, *_cpu;
    UIButton *_choose, *_switchView;
    NSMutableDictionary<NSString *, NSURL *> *_files;
    NSDictionary *_pins;
    NSString *_romName;
    BOOL _busy, _manualView, _receivedImage;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    self.view.backgroundColor = [UIColor colorWithWhite:0.045 alpha:1];
    _files = [NSMutableDictionary dictionary];
    _pins = [NSDictionary dictionaryWithContentsOfFile:
             [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Game/Pair.plist"]];
    _romName = [_pins[@"part"] boolValue] ? @"rom-part.img" : @"romfs.img";
    _screen = [G3Screen new];
    _art = [[MTKView alloc] initWithFrame:CGRectZero device:_screen.device];
    _art.enableSetNeedsDisplay = YES;
    _art.paused = YES;
    _art.hidden = YES;
    _art.userInteractionEnabled = NO;
    _art.accessibilityLabel = @"从游戏镜像读取的封面";
    _art.isAccessibilityElement = YES;
    _art.layer.cornerRadius = 10;
    _art.clipsToBounds = YES;
    [self.view addSubview:_art];

    UILabel *title = label(@"战神 III", 36, UIFontWeightBold, UIColor.whiteColor);
    UILabel *caption = label(@"CUSA01740    /    iOS 26+    /    Metal 4", 13, UIFontWeightSemibold, gold());
    _status = label(@"正在检查镜像", 21, UIFontWeightSemibold, UIColor.whiteColor);
    _rom = label(_romName, 15, UIFontWeightMedium, UIColor.lightGrayColor);
    _shaders = label(@"shaders.img", 15, UIFontWeightMedium, UIColor.lightGrayColor);
    _cpu = label(@"ARM64 模块", 15, UIFontWeightMedium, UIColor.lightGrayColor);
    _info = label(@"", 14, UIFontWeightRegular, UIColor.lightGrayColor);
    _choose = [UIButton buttonWithType:UIButtonTypeSystem];
    UIButtonConfiguration *button = [UIButtonConfiguration filledButtonConfiguration];
    button.title = @"选择镜像文件";
    button.baseBackgroundColor = [UIColor colorWithRed:0.55 green:0.12 blue:0.08 alpha:1];
    button.baseForegroundColor = UIColor.whiteColor;
    button.contentInsets = NSDirectionalEdgeInsetsMake(13,16,13,16);
    _choose.configuration = button;
    [_choose addTarget:self action:@selector(pick) forControlEvents:UIControlEventTouchUpInside];
    _switchView = [UIButton buttonWithType:UIButtonTypeSystem];
    _switchView.tintColor = gold();
    [_switchView setTitle:@"查看 Metal 4 输出" forState:UIControlStateNormal];
    [_switchView addTarget:self action:@selector(toggleOutput) forControlEvents:UIControlEventTouchUpInside];
    _switchView.hidden = YES;
    UIView *rule = [UIView new];
    rule.backgroundColor = [gold() colorWithAlphaComponent:0.4];
    [rule.heightAnchor constraintEqualToConstant:1].active = YES;
    _stack = [[UIStackView alloc] initWithArrangedSubviews:@[caption,title,rule,_status,
                                                            _rom,_shaders,_cpu,_info,_choose,_switchView]];
    _stack.axis = UILayoutConstraintAxisVertical;
    _stack.spacing = 12;
    [self.view addSubview:_stack];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(becameActive:)
                                                 name:UIApplicationDidBecomeActiveNotification object:nil];
    [self check];
}

- (void)becameActive:(NSNotification *)note {
    if (!self.presentedViewController) [self check];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    CGRect safe = CGRectInset(self.view.safeAreaLayoutGuide.layoutFrame, 24, 10);
    CGFloat w = safe.size.width, h = safe.size.height;
    BOOL landscape = w > h && w > 550;
    CGFloat textWidth = MIN(landscape && !_art.hidden ? w * 0.46 : w, 460);
    _stack.spacing = h < 390 ? 6 : 13;
    CGSize fit = [_stack systemLayoutSizeFittingSize:CGSizeMake(textWidth,0)
                       withHorizontalFittingPriority:UILayoutPriorityRequired
                             verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
    CGFloat banner = !_art.hidden && !landscape ? MIN(textWidth*0.56, MAX(0,h-fit.height-28)) : 0;
    CGFloat x = CGRectGetMidX(safe)-textWidth/2;
    CGFloat y = CGRectGetMidY(safe)-(fit.height+banner)/2;
    if (landscape && !_art.hidden) {
        x = CGRectGetMinX(safe);
        CGFloat width = w-textWidth-24;
        CGFloat height = MIN(h, width*9/16);
        _art.frame = CGRectMake(x+textWidth+24,CGRectGetMidY(safe)-height/2,width,height);
    } else {
        _art.frame = CGRectMake(x,y-10,textWidth,banner);
    }
    _stack.frame = CGRectMake(x,y+banner,textWidth,fit.height);
}

- (void)toggleOutput {
    _manualView = YES;
    [self switchOutput];
}

- (void)switchOutput {
    _screen.showVideo = !_screen.showVideo;
    _art.accessibilityLabel = _screen.showVideo ? @"游戏视频缓冲区" : @"从游戏镜像读取的封面";
    [_switchView setTitle:_screen.showVideo ? @"查看游戏封面" : @"查看 Metal 4 输出" forState:UIControlStateNormal];
    [_art setNeedsDisplay];
}

- (void)pick {
    UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc]
            initForOpeningContentTypes:@[UTTypeData] asCopy:NO];
    picker.allowsMultipleSelection = YES;
    picker.delegate = self;
    [self presentViewController:picker animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController *)picker didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    for (NSURL *url in urls) {
        NSString *name = url.lastPathComponent.lowercaseString;
        if (![@[_romName, @"shaders.img"] containsObject:name]) continue;
        [_files[name] stopAccessingSecurityScopedResource];
        [url startAccessingSecurityScopedResource];
        _files[name] = url;
    }
    [self check];
}

- (void)dealloc {
    for (NSURL *url in _files.allValues) [url stopAccessingSecurityScopedResource];
}

- (NSURL *)locate:(NSString *)name {
    if (_files[name]) return _files[name];
    NSURL *url = [directory(NSDocumentDirectory) URLByAppendingPathComponent:name];
    if (![NSFileManager.defaultManager isReadableFileAtPath:url.path]) return nil;
    [url setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    return url;
}

- (void)check {
    if (_busy) return;
    if (![_screen.device supportsFamily:MTLGPUFamilyMetal4]) {
        [self error:@"需要运行 iOS 26 或更高版本且支持 Metal 4 的设备。" retry:NO];
        return;
    }
    NSURL *rom = [self locate:_romName];
    NSURL *shaders = [self locate:@"shaders.img"];
    _rom.text = [_romName stringByAppendingString:rom ? @"　已找到" : @"　待选择"];
    _shaders.text = shaders ? @"shaders.img　已找到" : @"shaders.img　待选择";
    _cpu.text = @"ARM64　等待资源";
    _choose.hidden = NO;
    if (!rom || !shaders) {
        _status.text = @"载入本地资源";
        _info.text = @"请选择两份 .img 文件。也可把它们放入「文件」中本应用的文件夹，之后会自动读取。";
        [self.view setNeedsLayout];
        logStage(@"waiting", _info.text);
        return;
    }
    _busy = YES;
    _choose.hidden = YES;
    _status.text = @"正在校验镜像";
    _info.text = @"直接读取镜像，无需在手机上展开整包。";
    [self.view setNeedsLayout];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        @autoreleasepool { [self load:rom shaders:shaders]; }
    });
}

- (void)error:(NSString *)detail retry:(BOOL)retry {
    logStage(@"failed", detail);
    dispatch_async(dispatch_get_main_queue(), ^{
        self->_status.text = @"启动测试已停止";
        self->_info.text = detail;
        self->_choose.hidden = !retry;
        self->_busy = !retry;
        [self.view setNeedsLayout];
    });
}

- (void)load:(NSURL *)rom shaders:(NSURL *)shaders {
    NSString *bundle = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Game"];
    NSDictionary *pins = _pins;
    BOOL preview = [pins[@"preview"] boolValue];
    NSString *problem = nil;
    NSDictionary *assets = G3ReadVolumes(rom, shaders, pins, &problem);
    if (!assets) { [self error:problem retry:YES]; return; }
    logStage(@"mounted", @"DMROMFS1");
    NSError *error = nil;
    if (![_screen prepare:assets error:&error]) {
        [self error:error.localizedDescription ?: @"Metal 无法载入此着色器库" retry:YES];
        return;
    }
    NSString *metal = [NSString stringWithFormat:@"Metal 4　%lu 个着色器", (unsigned long)[assets[@"programs"] count]];
    logStage(@"metal", metal);
    __weak G3Controller *weakSelf = self;
    _screen.frameAvailable = ^(BOOL textured) {
        G3Controller *view = weakSelf;
        if (!view) return;
        if (view->_switchView.hidden) {
            view->_switchView.hidden = NO;
            view->_status.text = @"Metal 4 正在接收游戏画面";
            view->_info.text = @"启动清屏时，视频缓冲区会显示黑色。";
            [view.view setNeedsLayout];
        }
        if (textured && !view->_receivedImage) {
            view->_receivedImage = YES;
            if (!view->_manualView && !view->_screen.showVideo) [view switchOutput];
            view->_info.text = @"已收到游戏绘制的启动画面。";
        }
        if (view->_screen.showVideo) [view->_art setNeedsDisplay];
    };
    dispatch_async(dispatch_get_main_queue(), ^{
        self->_rom.text = preview ? @"rom-part.img　片头测试" :
            [pins[@"part"] boolValue] ? @"rom-part.img　开场测试" :
            [assets[@"compact"] boolValue] ? @"romfs.img　精简版 · 按块读取" : @"romfs.img　完整版 · 直接读取";
        self->_art.hidden = NO;
        self->_art.delegate = self->_screen;
        self->_screen.presented = ^(BOOL ok) {
            if (!ok) [weakSelf error:@"Metal 4 无法绘制封面" retry:NO];
        };
        [self->_art setNeedsDisplay];
        self->_shaders.text = metal;
        self->_status.text = @"正在初始化 ARM64 模块";
        self->_cpu.text = @"正在核对游戏函数";
        [self.view setNeedsLayout];
    });
    NSString *user = [directory(NSApplicationSupportDirectory).path stringByAppendingPathComponent:@"User"];
    [NSFileManager.defaultManager createDirectoryAtPath:user withIntermediateDirectories:YES attributes:nil error:nil];
    G3BootReport report = {0};
    G3Display display = _screen.display;
    display.preview = preview;
    int result = gow3_ios_boot(bundle.fileSystemRepresentation,rom.fileSystemRepresentation,
                              user.fileSystemRepresentation,display,&report);
    if (result < 0 || report.modules != 2 || report.functions != [pins[@"functions"] unsignedLongLongValue]) {
        [self error:report.error[0] ? [NSString stringWithUTF8String:report.error]
                                    : @"游戏模块或函数表未通过校验" retry:NO];
        return;
    }
    NSString *summary = [NSString stringWithFormat:@"ARM64　%llu 个模块 · %llu 个函数",report.modules,report.functions];
    NSString *pending = [NSString stringWithUTF8String:report.missing];
    if ([pending isEqualToString:@"GNM multiple render targets"]) pending = @"多颜色目标绘制（MRT）";
    if ([pending isEqualToString:@"GNM post-processing"]) pending = @"GNM 后处理";
    if ([pending isEqualToString:@"GNM RG16F reduction"]) pending = @"RG16F 降采样";
    if (preview && !report.preview_complete) {
        [self error:pending.length ? [@"片头测试停在 " stringByAppendingString:pending] : @"未收到片头画面" retry:NO];
        return;
    }
    NSString *status = report.video_open ? @"Metal 4 启动测试" : @"游戏模块已加载";
    NSString *detail = [NSString stringWithFormat:@"完成 %llu 次绘制、%llu 次换帧。%@暂时无法游玩。",report.draws,report.flips,
                        pending.length ? [NSString stringWithFormat:@"停在 %@。",pending] : @""];
    if (report.preview_complete) {
        status = @"片头首帧测试通过";
        detail = @"已显示游戏绘制的第一帧。极简镜像仅供启动测试，不含后续关卡。";
    }
    logStage(@"preview",[summary stringByAppendingFormat:@" · %@ · %@",status,detail]);
    dispatch_async(dispatch_get_main_queue(), ^{
        self->_screen.frameAvailable = nil;
        if (self->_screen.showVideo != preview && !self->_manualView) [self switchOutput];
        self->_cpu.text = summary;
        self->_art.preferredFramesPerSecond = 60 / (report.flip_rate + 1);
        self->_status.text = status;
        self->_info.text = detail;
        [self.view setNeedsLayout];
        [self->_art setNeedsDisplay];
    });
}
@end

@interface G3Scene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic,strong) UIWindow *window;
@end
@implementation G3Scene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = [G3Controller new];
    [self.window makeKeyAndVisible];
}
@end
@interface G3App : UIResponder <UIApplicationDelegate> @end
@implementation G3App
- (UISceneConfiguration *)application:(UIApplication *)app configurationForConnectingSceneSession:(UISceneSession *)session
                              options:(UISceneConnectionOptions *)options {
    UISceneConfiguration *config = [[UISceneConfiguration alloc] initWithName:@"Main" sessionRole:session.role];
    config.delegateClass = G3Scene.class;
    return config;
}
@end
int main(int argc, char **argv) {
    @autoreleasepool { return UIApplicationMain(argc,argv,nil,NSStringFromClass(G3App.class)); }
}

// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>
@interface G3TouchPad : UIView
@property(nonatomic) BOOL controlsHidden;
@property(nonatomic,readonly) BOOL editingLayout;
- (void)editLayoutWithCompletion:(void (^)(void))completion;
@property(nonatomic,readonly) BOOL controllerConnected, usingController;
- (void)useController:(BOOL)physical;
- (void)reset;
- (CGRect)performanceHUDFrameWithWidth:(CGFloat)width height:(CGFloat)height;
@end

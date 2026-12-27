// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>
@interface G3TouchPad : UIView
@property(nonatomic) BOOL controlsHidden;
@property(nonatomic,readonly) BOOL editingLayout;
- (void)editLayoutWithCompletion:(void (^)(void))completion;
- (void)reset;
- (CGRect)performanceHUDFrameWithWidth:(CGFloat)width height:(CGFloat)height;
@end

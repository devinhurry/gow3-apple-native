// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>

// Reserve the same space for controllers when fitting the portrait picture.
static inline CGFloat g3PortraitPadHeight(CGFloat height) {
    return MIN(height*.52,350);
}

@interface G3TouchPad : UIView
@property(nonatomic) BOOL controlsHidden;
@property(nonatomic,readonly) BOOL editingLayout;
- (void)editLayoutWithCompletion:(void (^)(void))completion;
@property(nonatomic,readonly) BOOL controllerConnected, usingController;
- (void)useController:(BOOL)physical;
- (void)reset;
- (CGRect)performanceHUDFrameWithWidth:(CGFloat)width height:(CGFloat)height;
@end

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#import "PlayOutput.h"

static NSString *const G3OutputHeightKey=@"G3PrePlayOutputHeight";
static NSString *const G3MetalFXKey=@"G3SpatialMetalFX";

static inline unsigned g3MobileOutput(NSUserDefaults *defaults) {
    id height=[defaults objectForKey:G3OutputHeightKey];
    for (unsigned i=1;i<G3OutputModeCount;++i)
        if ([@(g3OutputHeights[i]) isEqual:height]) return g3OutputHeights[i];
    return 0;
}

static inline UIMenu *g3MobileOutputMenu(unsigned selected,void (^selectHeight)(unsigned)) {
    NSMutableArray *items=[NSMutableArray array];
    for (unsigned i=0;i<G3OutputModeCount;++i) {
        unsigned height=g3OutputHeights[i];
        UIAction *item=[UIAction actionWithTitle:g3OutputLabel(height) image:nil identifier:nil handler:^(UIAction *action) {
            selectHeight(height);
        }];
        if (selected==height) item.state=UIMenuElementStateOn;
        [items addObject:item];
    }
    return [UIMenu menuWithTitle:[@"输出分辨率  ·  " stringByAppendingString:g3OutputLabel(selected)] children:items];
}

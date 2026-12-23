// SPDX-License-Identifier: GPL-2.0-or-later
// PS4 Native ordering, adapted to the active Objective-C encoder. See
// third_party/ps4-native-mac/README.md for source ranges and attribution.
#pragma once
#import <Metal/Metal.h>
#define constexpr static const
#include "third_party/ps4-native-mac/ordering_types.inc"
#undef constexpr

static inline void orderedRender(id<MTL4RenderCommandEncoder> encoder) {
    struct { __unsafe_unretained id<MTL4RenderCommandEncoder> renc; } x={encoder};
#include "third_party/ps4-native-mac/ordering_render.inc"
}
static inline void orderedCompute(id<MTL4ComputeCommandEncoder> encoder) {
    struct { __unsafe_unretained id<MTL4ComputeCommandEncoder> cenc; } x={encoder};
#include "third_party/ps4-native-mac/ordering_compute.inc"
}

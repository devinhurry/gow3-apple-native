// SPDX-License-Identifier: GPL-2.0-or-later
#include <metal_stdlib>
using namespace metal;

struct ShadowColor {
    float4 value [[color(0)]];
};

// The producer draws into sRGB; lighting reads the stored codes as UNORM.
kernel void g3_shadow_resolve(imageblock<ShadowColor> tile,
        ushort2 local [[thread_position_in_threadgroup]], uint2 pixel [[thread_position_in_grid]],
        texture2d<float,access::write> output [[texture(0)]]) {
    if (pixel.x >= output.get_width() || pixel.y >= output.get_height()) return;
    float4 a = tile.read(local, 0, imageblock_data_rate::sample).value;
    float4 b = tile.read(local, 1, imageblock_data_rate::sample).value;
    ushort4 x = ushort4(as_type<uchar4>(pack_float_to_srgb_unorm4x8(a)));
    ushort4 y = ushort4(as_type<uchar4>(pack_float_to_srgb_unorm4x8(b)));
    // UNORM resolve rounds a half-code upward. Adding the decoded floats
    // directly loses one code at ties on the Apple GPU.
    output.write(float4((x+y+1u)>>1) / 255.f, pixel);
}

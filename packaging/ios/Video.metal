// SPDX-License-Identifier: GPL-2.0-or-later
#include <metal_stdlib>
using namespace metal;

kernel void g3_video_gamma(texture2d<float,access::read> scene [[texture(0)]],
                           texture2d<float,access::write> output [[texture(1)]],
                           constant float &gamma [[buffer(0)]],
                           uint2 p [[thread_position_in_grid]]) {
    float4 color=scene.read(p);
    output.write(float4(pow(max(color.rgb,0.0f),float3(gamma)),color.a),p);
}

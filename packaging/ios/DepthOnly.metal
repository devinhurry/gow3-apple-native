// SPDX-License-Identifier: GPL-2.0-or-later
#include <metal_stdlib>
using namespace metal;

// Match the guest point fetch in g3_read_depth[_single]. Do not average
// samples or reduce precision when the consumer needs only the Z plane.
kernel void g3_depth_only_msaa(depth2d_ms<float, access::read> z [[texture(0)]],
                               texture2d<float, access::write> depthOut [[texture(1)]],
                               uint2 p [[thread_position_in_grid]]) {
    depthOut.write(float4(z.read(p, 0), 0, 0, 1), p);
}

kernel void g3_depth_only_single(depth2d<float, access::read> z [[texture(0)]],
                                 texture2d<float, access::write> depthOut [[texture(1)]],
                                 uint2 p [[thread_position_in_grid]]) {
    depthOut.write(float4(z.read(p), 0, 0, 1), p);
}

// A visibility slot holds a 64-bit sample count. Keep all indexed draw
// arguments intact except instanceCount for an empty query. The CPU fills
// the batch before this command buffer can be committed.
kernel void g3_predicate_indexed(device uint *batch [[buffer(0)]],
                                 device const uint2 *counts [[buffer(1)]],
                                 uint i [[thread_position_in_grid]]) {
    if (i>=batch[0]) return;
    device uint *row=batch+1+6*i;
    uint2 count=counts[row[5]];
    if ((count.x|count.y)==0) row[1]=0;
}

// The scene is the original unorm VideoOut view, before its fixed-size
// resolve. Menus and decoded movie frames without geometry are one plane.
kernel void g3_temporal_inputs(texture2d<float,access::read> scene [[texture(0)]],
                               texture2d<float,access::read> plane [[texture(1)]],
                               texture2d<float,access::write> color [[texture(2)]],
                               texture2d<float,access::write> depth [[texture(3)]],
                               constant float4 &params [[buffer(0)]],uint2 p [[thread_position_in_grid]]) {
    float4 v=scene.read(p);
    color.write(float4(pow(max(v.rgb,0.f),float3(params.x)),v.a),p);
    // A private capture is already in MetalFX's R32Float format. When
    // gamma still needs conversion, leave that depth allocation untouched.
    if (!params.z) depth.write(params.y ? plane.read(p) : float4(1),p);
}

// The matcher measures current-to-previous displacement in quarter-size
// pixels. Remove viewport jitter from motion before passing it to MetalFX.
kernel void g3_temporal_vectors(texture2d<float> field [[texture(0)]],
                                texture2d<float,access::write> motion [[texture(1)]],
                                constant float4 &params [[buffer(0)]],uint2 p [[thread_position_in_grid]]) {
    constexpr sampler s(coord::pixel,filter::linear,address::clamp_to_edge);
    float2 v=0;
    if (params.x) {
        v=field.sample(s,(float2(p)+.5f)*.25f).xy*4.f;
        if (any(v!=0.f)) v-=params.yz;
    }
    motion.write(float4(v,0,0),p);
}

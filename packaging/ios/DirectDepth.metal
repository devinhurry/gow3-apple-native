// SPDX-License-Identifier: GPL-2.0-or-later
#include <metal_stdlib>
using namespace metal;

// The fullscreen vertex stage still uses the original three clip positions.
// The 36 motion constants are UV scale/offset and two column-major matrices.
struct DepthPost {
    float4 color [[color(0)]];
    float depth [[depth(any)]];
};

struct MotionScene {
    uint prefix[31];
    uint physical, logical;
};

static float2 extent(uint size) {
    return float2(size & 65535u, size >> 16);
}

static float2 motionUV(float4 position, constant MotionScene &scene, constant float4 *c) {
    float2 pixel = position.xy * (extent(scene.logical) / extent(scene.physical));
    return c[0].xy * pixel + c[0].zw;
}

static DepthPost motionPost(float2 uv, float z, bool visible, constant float4 *c) {
    float2 clip = float2(2.f * uv.x - 1.f, 1.f - 2.f * uv.y);
    // Keep the guest addition order and both perspective divides. Even
    // world.w after the first divide can differ from 1 by one ULP.
    float4 world = c[1] * clip.x + (c[2] * clip.y + (c[3] * (2.f*z - 1.f) + c[4]));
    world *= 1.f / world.w;
    float3 prev = c[5].xyw * world.x + (c[6].xyw * world.y +
                 (c[7].xyw * world.z + c[8].xyw * world.w));
    float2 v = prev.xy * (1.f / prev.z) - clip;
    float speed = precise::sqrt(v.y*v.y + v.x*v.x);
    if (speed > 0.0001f) v = (v * min(1.f, speed * 10.f)) * (1.f / speed);
    return {float4(1.f, 0.5f * v.yx + 0.5f, 1.f), visible ? z : 1.f};
}

fragment DepthPost g3_motion_from_depth(float4 position [[position]],
                                        constant MotionScene &scene [[buffer(0)]],
                                        constant float4 *c [[buffer(2)]],
                                        depth2d<float> depth [[texture(0)]],
                                        texture2d<uint> stencil [[texture(1)]],
                                        sampler pointZ [[sampler(0)]],
                                        sampler pointS [[sampler(1)]]) {
    float2 uv = motionUV(position, scene, c);
    // Only the point fetch is biased. Reconstruct the position with the
    // original UV, including the guest Y flip and [-1,1] depth convention.
    float2 tap = uv - 0.0001f;
    float z = depth.sample(pointZ, tap);
    bool visible = stencil.sample(pointS, tap).x >= 128u;
    return motionPost(uv, z, visible, c);
}

// The existing extraction pass selects sample zero in both planes. MSAA
// textures have no sampler. Apply nearest, clamp-to-edge in physical pixels
// to the biased lookup only. The velocity still uses the unmodified UV.
fragment DepthPost g3_motion_from_msaa(float4 position [[position]],
                                       constant MotionScene &scene [[buffer(0)]],
                                       constant float4 *c [[buffer(2)]],
                                       depth2d_ms<float, access::read> depth [[texture(0)]],
                                       texture2d_ms<uint, access::read> stencil [[texture(1)]]) {
    float2 uv = motionUV(position, scene, c);
    float2 size = float2(depth.get_width(), depth.get_height());
    uint2 p = uint2(clamp((uv - 0.0001f) * size, float2(0.f), size - 1.f));
    return motionPost(uv, depth.read(p, 0), stencil.read(p, 0).x >= 128u, c);
}

static DepthPost linearPost(float z, float4 c) {
    float linear = -c.w * (1.f / ((2.f*z - c.z) - 1.f));
    return {float4(linear), z};
}

fragment DepthPost g3_linear_from_depth(float4 position [[position]],
                                        constant float4 &c [[buffer(2)]],
                                        depth2d<float, access::read> depth [[texture(0)]]) {
    // g3PostDepthCoordinates has established a shared physical pixel grid.
    return linearPost(depth.read(uint2(position.xy)), c);
}

fragment DepthPost g3_linear_from_msaa(float4 position [[position]],
                                       constant float4 &c [[buffer(2)]],
                                       depth2d_ms<float, access::read> depth [[texture(0)]]) {
    return linearPost(depth.read(uint2(position.xy), 0), c);
}

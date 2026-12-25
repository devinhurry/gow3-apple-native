// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone opt-in QA tool; no production shader package uses these kernels.
#include <metal_stdlib>
using namespace metal;

// Input coordinates in the actual bound views; one point per thread, max 8.
// The host must independently join immutable producer and resolved events,
// supplied view shape and sample counts, and the actual same output's feet.
kernel void gaia_shadow_color_d2(texture2d_ms<float, access::read> msaa [[texture(0)]],
                              texture2d<float, access::read> resolve [[texture(1)]],
                              constant uint4 *point [[buffer(0)]],
                              device float4 *result [[buffer(1)]],
                              constant uint &count [[buffer(2)]],
                              uint i [[thread_position_in_grid]]) {
    if(i>=min(count,8u)) return;
    uint2 p=point[i].xy;
    result[i*2+1]=float4(0);
    if(msaa.get_num_samples()!=2 || p.x>=msaa.get_width() || p.y>=msaa.get_height() ||
       p.x>=resolve.get_width() || p.y>=resolve.get_height()) {
        result[i*2]=float4(0);
        return;
    }
    // Read the shader-visible component from each actual bound view.
    result[i*2]=float4(msaa.read(p,0).r,msaa.read(p,1).r,resolve.read(p).r,1.f);
    uint2 q=point[i].zw;
    if(q.x<resolve.get_width() && q.y<resolve.get_height()) {
        float4 ra=resolve.read(q);
        result[i*2+1]=float4(ra.r,ra.a,0.f,1.f);
    }
}

// Separate causal lane: only the actual D2 slot 3, never an earlier MSAA view.
kernel void gaia_shadow_slot3_d2(texture2d<float, access::read> resolve [[texture(1)]],
                                 constant uint4 *point [[buffer(0)]],
                                 device float4 *result [[buffer(1)]],
                                 constant uint &count [[buffer(2)]],
                                 uint i [[thread_position_in_grid]]) {
    if(i>=min(count,8u)) return;
    result[i*2]=float4(0);
    result[i*2+1]=float4(0);
    uint2 q=point[i].zw;
    if(q.x>=resolve.get_width() || q.y>=resolve.get_height()) return;
    float4 ra=resolve.read(q);
    result[i*2+1]=float4(ra.r,ra.a,0.f,1.f);
}

// Only bind when the selected depth/stencil owner legally exposes a typed
// MSAA stencil plane. A missing/unsupported view is explicitly unknown.
kernel void gaia_shadow_stencil(texture2d_ms<uint, access::read> stencil [[texture(0)]],
                                constant uint4 *point [[buffer(0)]],
                                device uint4 *result [[buffer(1)]],
                                constant uint &count [[buffer(2)]],
                                uint i [[thread_position_in_grid]]) {
    if(i>=min(count,8u)) return;
    uint2 p=point[i].xy;
    if(stencil.get_num_samples()!=2 || p.x>=stencil.get_width() || p.y>=stencil.get_height()) {
        result[i]=uint4(0);
        return;
    }
    result[i]=uint4(stencil.read(p,0).r,stencil.read(p,1).r,0,1);
}

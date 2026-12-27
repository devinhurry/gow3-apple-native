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

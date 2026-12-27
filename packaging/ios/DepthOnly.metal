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

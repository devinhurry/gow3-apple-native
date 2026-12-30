// SPDX-License-Identifier: GPL-2.0-or-later
// Fixed replay only. Preserve the raw depth bits and all eight stencil
// bits. Store a nonzero tag so an unwritten sample cannot pass by chance.
#include <metal_stdlib>
using namespace metal;

kernel void inspectSingle(depth2d<float,access::read> depth [[texture(0)]],
                          texture2d<uint,access::read> stencil [[texture(1)]],
                          device uint2 *out [[buffer(0)]], uint2 p [[thread_position_in_grid]]) {
    uint i=p.y*depth.get_width()+p.x;
    out[i]=uint2(as_type<uint>(depth.read(p)),0x100u | stencil.read(p).x);
}

kernel void inspectDouble(depth2d_ms<float,access::read> depth [[texture(0)]],
                          texture2d_ms<uint,access::read> stencil [[texture(1)]],
                          device uint2 *out [[buffer(0)]], uint2 p [[thread_position_in_grid]]) {
    uint i=2*(p.y*depth.get_width()+p.x);
    for (uint s=0;s<2;s++)
        out[i+s]=uint2(as_type<uint>(depth.read(p,s)),0x100u | stencil.read(p,s).x);
}

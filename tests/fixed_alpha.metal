// SPDX-License-Identifier: GPL-2.0-or-later
// Post-completion inspection only. The texture view is UNORM, so reading
// a byte and rounding back to UNORM8 avoids any sRGB conversion.
#include <metal_stdlib>
using namespace metal;

kernel void inspectAlpha(texture2d_ms<float, access::read> color [[texture(0)]],
                         device uint *planes [[buffer(0)]], uint2 p [[thread_position_in_grid]]) {
    uint pixels=color.get_width()*color.get_height();
    uint i=p.y*color.get_width()+p.x;
    for (uint s=0;s<2;s++) {
        uint index=s*pixels+i;
        planes[index]=as_type<uint>(uchar4(round(color.read(p,s).bgra*255.0f)));
        planes[2*pixels+index]=index+1;
    }
}

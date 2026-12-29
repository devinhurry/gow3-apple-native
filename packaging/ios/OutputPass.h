// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "PostCoverage.h"

// A fill can wait only for one unconditional four-vertex strip in this
// immutable PM4 chunk. Cross register edits and padding, never even a
// cache event, a predicate, a label, an IB or an unrelated draw.
static inline bool g3OutputStripAhead(const uint32_t *p,uint32_t count) {
    while (p && count) {
        uint32_t header=*p;
        if ((header>>30)==2) { ++p; --count; continue; }
        unsigned n=2+((header>>16)&0x3fff);
        if ((header>>30)!=3 || n>count || (header&1)) return false;
        switch ((header>>8)&255) {
            case 0x2d: return n==3 && p[1]==4 && p[2]==2;
            case 0x10: break;
            case 0x28: case 0x2a: case 0x2f:
                if (n!=2) return false;
                break;
            case 0x69: case 0x76: case 0x79:
                if (n<3 || p[1]>=0x400 || n-2>0x400-p[1]) return false;
                break;
            default: return false;
        }
        p+=n;
        count-=n;
    }
    return false;
}

static inline bool g3OutputPair(const G3Draw *fill,const G3Draw *strip) {
    return fill->address && fill->address==strip->address && fill->format==0x28e28 &&
        strip->format==fill->format && fill->color_samples==1 && strip->color_samples==1 &&
        fill->width==strip->width && fill->height==strip->height &&
        strip->color_source!=strip->address && g3PostCoverage(fill)==G3FillColor &&
        g3PostCoverage(strip)==G3OutputColor;
}

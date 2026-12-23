// SPDX-License-Identifier: GPL-2.0-or-later
// PM4 op_cursor adapter for nxnative pass_split_enough_left (cut_impl.inc).
#pragma once
typedef struct { unsigned op,draws,reg; } G3Lookahead;
static inline int g3InspectPass(const G3Draw *d,unsigned minimum,G3Lookahead *reason) {
    *reason=(G3Lookahead){0};
    unsigned draws=0, left=d->remaining;
    const uint32_t *q=d->following;
    for (unsigned guard=0;guard<2048 && left;guard++) {
        uint32_t h=*q;
        if (h>>30==2) { ++q; --left; continue; }
        unsigned n=2+((h>>16)&0x3fff);
        if ((h>>30)!=3 || n>left) return 0;
        reason->op=(h>>8)&255;
        switch (reason->op) {
            case 0x27: case 0x2d:
                reason->draws=++draws;
                if (draws>=minimum) return 1;
                break;
            case 0x69: {
                unsigned base=q[1];
                if (base>=0x400 || n-2>0x400-base) return 0;
                for (unsigned i=0;i<n-2;i++) {
                    unsigned reg=base+i;
                    if (((reg>=0x10 && reg<=0x17) || (reg>=0x318 && reg<0x390)) &&
                        q[2+i]!=d->context[reg]) { reason->reg=reg; return 0; }
                }
                break;
            }
            case 0x10: case 0x28: case 0x2a: case 0x2f: case 0x76: case 0x79: break;
            default: return 0;
        }
        reason->op=0;
        q+=n;
        left-=n;
    }
    return 0;
}
static inline int g3EnoughDraws(const G3Draw *d,unsigned minimum) {
    G3Lookahead reason;
    return g3InspectPass(d,minimum,&reason);
}

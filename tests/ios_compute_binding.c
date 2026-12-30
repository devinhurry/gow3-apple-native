// SPDX-License-Identifier: GPL-2.0-or-later
#include "ComputeBinding.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>

static void aliases_share_writes(void) {
    // Views 0 and 1 are connected only through view 2. View 3 has the
    // same numeric offsets but a different backing; view 4 just touches.
    G3ComputeView v[] = {
        {.physical=100,.bytes=8,.fd=7},
        {.physical=114,.bytes=8,.fd=7},
        {.physical=106,.bytes=10,.fd=7},
        {.physical=100,.bytes=8,.fd=8},
        {.physical=122,.bytes=2,.fd=7},
        {.physical=0,.bytes=0,.fd=-1},
    };
    G3ComputeSpan s[6];
    assert(g3ComputePlan(v,6,s));
    unsigned root=g3ComputeRoot(v,0);
    assert(root==g3ComputeRoot(v,1) && root==g3ComputeRoot(v,2));
    assert(root!=g3ComputeRoot(v,3) && root!=g3ComputeRoot(v,4));
    assert(s[root].fd==7 && s[root].lo==100 && s[root].hi==122);
    assert(s[g3ComputeRoot(v,3)].fd==8 && s[g3ComputeRoot(v,3)].hi==108);
    assert(s[g3ComputeRoot(v,4)].lo==122 && s[g3ComputeRoot(v,4)].hi==124);

    // Match the runtime's offsets within the shared staging allocation.
    uint8_t shared[22],other[8];
    memset(shared,0,sizeof shared);memset(other,0,sizeof other);
    uint8_t *a=shared+v[0].physical-s[root].lo;
    uint8_t *b=shared+v[1].physical-s[root].lo;
    uint8_t *bridge=shared+v[2].physical-s[root].lo;
    a[6]=0x35;bridge[8]=0xa7;
    assert(bridge[0]==0x35 && b[0]==0xa7 && other[6]==0);
}

static void rejects_invalid_ranges(void) {
    G3ComputeView v[13]={{0}};G3ComputeSpan s[13];
    assert(!g3ComputePlan(v,13,s));
    v[0]=(G3ComputeView){.physical=UINT64_MAX-2,.bytes=3,.fd=1};
    assert(!g3ComputePlan(v,1,s));
    v[0]=(G3ComputeView){.physical=0,.bytes=1,.fd=-1};
    assert(!g3ComputePlan(v,1,s));
    v[0]=(G3ComputeView){.physical=0,.bytes=32u*1024*1024+1,.fd=1};
    assert(!g3ComputePlan(v,1,s));
    // Neither individual view is too large, but their overlapping union is.
    v[0]=(G3ComputeView){.physical=0,.bytes=32u*1024*1024,.fd=1};
    v[1]=(G3ComputeView){.physical=32u*1024*1024-1,.bytes=2,.fd=1};
    assert(!g3ComputePlan(v,2,s));
}

static void disjoint_snapshots(void) {
    G3ComputeView v[]={
        {.physical=120,.bytes=12,.address=0x1000,.fd=5},
        {.physical=100,.bytes=12,.address=0x2000,.fd=5},
        {.physical=108,.bytes=16,.address=0x4000,.fd=5},
        {.physical=108,.bytes=16,.address=0x6000,.fd=5},
        {.physical=104,.bytes=4,.address=0x8000,.fd=5},
        {.physical=100,.bytes=4,.address=0x9000,.fd=6},
        {.physical=132,.bytes=1,.address=0xa000,.fd=5},
        {.fd=-1},
    };
    G3ComputeSlice r[12]; G3ComputeSpan s[12];
    unsigned n;
    assert(g3ComputePlan(v,8,s) && g3ComputeSlices(v,8,s,r,&n) && n==5);
    unsigned count=0,root=g3ComputeRoot(v,0);
    for (unsigned i=0;i<n;i++) if (r[i].root==root) {
        const uintptr_t address[]={0x2000,0x4004,0x1004};
        const unsigned offsets[]={0,12,24},bytes[]={12,12,8};
        assert(count<3 && r[i].address==address[count] && r[i].offset==offsets[count] && r[i].bytes==bytes[count]);
        count++;
    }
    assert(count==3);
    s[root].hi++;
    assert(!g3ComputeSlices(v,8,s,r,&n));
    v[1].address=UINTPTR_MAX-8;
    assert(g3ComputePlan(v,8,s) && !g3ComputeSlices(v,8,s,r,&n));
    assert(!g3ComputeSlices(v,13,s,r,&n));
    assert(g3ComputeSlices(v,0,s,r,&n) && n==0);
}

static void snapshot_coverage(void) {
    // Across varied descriptor orders, every physical byte must be loaded
    // once, from a virtual view that actually maps it, into its own root.
    uint32_t seed=431;
    for (unsigned trial=0;trial<4096;trial++) {
        G3ComputeView v[12]={0};
        G3ComputeSlice r[12]; G3ComputeSpan s[12];
        uint8_t want[2][96]={0},got[2][96]={0};
        unsigned n;
        for (unsigned j=0;j<12;j++) {
            seed=1664525u*seed+1013904223u;
            v[j]=(G3ComputeView){.address=(j+1)*256,.physical=(seed>>8)%64,.bytes=(seed>>16)%33,.fd=(int)(seed>>31)};
            memset(want[v[j].fd]+v[j].physical,1,v[j].bytes);
        }
        assert(g3ComputePlan(v,12,s) && g3ComputeSlices(v,12,s,r,&n) && n<=12);
        for (unsigned i=0;i<n;i++) {
            unsigned j=r[i].address/256-1,delta=r[i].address%256;
            assert(j<12 && r[i].bytes && delta+r[i].bytes<=v[j].bytes);
            assert(r[i].root==g3ComputeRoot(v,j));
            assert(v[j].physical+delta==s[r[i].root].lo+r[i].offset);
            for (unsigned k=0;k<r[i].bytes;k++) got[v[j].fd][v[j].physical+delta+k]++;
        }
        assert(!memcmp(want,got,sizeof got));
    }
}

int main(void) {
    disjoint_snapshots();
    snapshot_coverage();
    aliases_share_writes();
    rejects_invalid_ranges();
    return 0;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "GaiaD2Input.h"
#include <assert.h>
static uint32_t bits(float n){uint32_t b;memcpy(&b,&n,sizeof b);return b;}
int main(void) {
    assert(g3_gaia_d2_can_observe(true,true,true,true));
    assert(!g3_gaia_d2_can_observe(false,true,true,true));
    assert(!g3_gaia_d2_can_observe(true,false,true,true));
    assert(!g3_gaia_d2_can_observe(true,true,false,true));
    assert(!g3_gaia_d2_can_observe(true,true,true,false));
    G3GaiaD2Input t={.scene=1280|(720u<<16),.logicalScene=1280|(720u<<16),.sizeInBytes=160};
    t.alias[4]=t.alias[5]=bits(1);
    unsigned x=99,y=99;
    assert(g3_gaia_d2_texel(&t,600.5f,635.5f,1280,720,&x,&y) && x==600 && y==635);
    t.logicalSlot3=1280|(720u<<16);
    assert(g3_gaia_d2_texel(&t,600.5f,635.5f,640,360,&x,&y) && x==300 && y==317);
    t.logicalSlot3=0; t.scene=0; t.offsetWord=8;
    t.alias[6]=t.alias[7]=bits(1); t.alias[8]=bits(5); t.alias[9]=bits(-12);
    assert(g3_gaia_d2_texel(&t,600.5f,635.5f,1280,720,&x,&y) && x==605 && y==623);
    t.sizeInBytes=8*4; // offsets read as zero when reflection's SSBO bounds say no.
    assert(g3_gaia_d2_texel(&t,600.5f,635.5f,1280,720,&x,&y) && x==600 && y==635);
    t.sizeInBytes=160;
    assert(!g3_gaia_d2_texel(&t,600.5f,1.5f,1280,720,&x,&y) && x==600 && y==635);
    t.alias[8]=bits(INFINITY);
    assert(!g3_gaia_d2_texel(&t,5,5,1280,720,&x,&y));
    t.offsetWord=255;
    assert(!g3_gaia_d2_texel(&t,5,5,1280,720,&x,&y));
}

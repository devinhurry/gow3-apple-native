#include "../packaging/ios/AirTitleFragmentAux.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    uint32_t words[256]={0}; words[29]=words[30]=1680|(720u<<16);words[33]=8|(8u<<16);words[34]=256|(256u<<16);
    const uint32_t scene=words[29], image=words[33], atlas=words[34];
    unsigned route=g3AirTitlePSRoute(0xeb50917148e7d775ULL,"g3_eb50917148e7d775_1");
    assert(route==1 && g3AirTitleFragmentAux(words,route,1680,720,0,1,3,2));
    assert(words[29]==scene && words[30]==scene && words[31]==scene && words[32]==scene && words[33]==image && words[34]==atlas);
    assert(!g3AirTitleFragmentAux(words,route,1680,720,0,1,3,2));
    words[31]=words[32]=0;
    assert(!g3AirTitleFragmentAux(words,route,1280,720,0,1,3,2));
    assert(!g3AirTitleFragmentAux(words,route,1560,720,0,1,3,2));
    assert(!g3AirTitleFragmentAux(words,route,1680,720,1,1,3,2));
    assert(!g3AirTitleFragmentAux(words,route,1680,720,0,1,4,2));
    assert(!g3AirTitlePSRoute(0xeb50917148e7d775ULL,"g3_eb50917148e7d775_0"));
    assert(!g3AirTitlePSRoute(0xeb50917148e7d775ULL,"g3_b82b5d27788ca516_1"));
    assert(!g3AirTitlePSRoute(0xeb50917148e7d775ULL,NULL));
    route=g3AirTitlePSRoute(0xb82b5d27788ca516ULL,"g3_b82b5d27788ca516_1");
    assert(route==2 && g3AirTitleFragmentAux(words,route,1680,720,0,1,2,1));
    words[31]=words[32]=0;
    route=g3AirTitlePSRoute(0x37a92f12625e805dULL,"g3_37a92f12625e805d_2");
    assert(route==3 && g3AirTitleFragmentAux(words,route,1680,720,0,1,4,3));
    puts("Hor+ exact selected fragment AuxData: 3 positive and 8 negative cases");
}

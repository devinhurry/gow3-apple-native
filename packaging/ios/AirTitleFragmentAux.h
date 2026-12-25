// Selected 2c5209 guest fragment alias matrix; default-off Air lab.
#ifndef G3_AIR_TITLE_FRAGMENT_AUX_H
#define G3_AIR_TITLE_FRAGMENT_AUX_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
enum { G3AirSceneWord=31, G3AirLogicalSceneWord=32, G3AirImageWord0=33 };
typedef struct {
    uint32_t viewport[4], user[16], bufferOffsets[10], motion, scene, logicalScene, logicalImages[128];
} G3AirTitleAuxLayout;
_Static_assert(offsetof(G3AirTitleAuxLayout,scene)==124,"selected PS AuxData scene ABI");
_Static_assert(offsetof(G3AirTitleAuxLayout,logicalScene)==128,"selected PS AuxData logical scene ABI");
_Static_assert(offsetof(G3AirTitleAuxLayout,logicalImages)==132,"selected PS AuxData image array ABI");
static inline unsigned g3AirTitlePSRoute(uint64_t program,const char *alias) {
    if (!alias) return 0;
    if (program==0xeb50917148e7d775ULL && !strcmp(alias,"g3_eb50917148e7d775_1")) return 1;
    if (program==0xb82b5d27788ca516ULL && !strcmp(alias,"g3_b82b5d27788ca516_1")) return 2;
    if (program==0x37a92f12625e805dULL && !strcmp(alias,"g3_37a92f12625e805d_2")) return 3;
    return 0;
}
static inline bool g3AirTitleFragmentAux(uint32_t words[256],unsigned route,unsigned width,unsigned height,
                                         unsigned base,unsigned buffers,unsigned images,unsigned samplers) {
    static const unsigned expectImages[]={0,3,2,4},expectSamplers[]={0,2,1,3};
    if (route<1 || route>3 || width!=1680 || height!=720 || base || buffers!=1 ||
        images!=expectImages[route] || samplers!=expectSamplers[route] ||
        words[G3AirSceneWord] || words[G3AirLogicalSceneWord]) return false;
    words[G3AirSceneWord]=words[G3AirLogicalSceneWord]=width|(height<<16);
    return true;
}
#endif

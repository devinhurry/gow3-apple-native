// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef G3_GAIA_D2_INPUT_H
#define G3_GAIA_D2_INPUT_H
#include <stdbool.h>
#include <stdint.h>
#include <math.h>
#include <string.h>

// The prior MSAA slot-4 view is deliberately not a parameter.
static inline bool g3_gaia_d2_can_observe(bool bench,bool orderedSlot3,bool exactBinding,bool frameOpen) {
    return bench && orderedSlot3 && exactBinding && frameOpen;
}

typedef struct {
    uint32_t scene, logicalScene, logicalSlot3, sizeInBytes, offsetWord;
    uint32_t alias[40]; // Exact 10 x uint4 declaration in both original D2 shaders.
} G3GaiaD2Input;

static inline float g3_gaia_d2_constant(const G3GaiaD2Input *s,unsigned i) {
    unsigned at=i+((s->offsetWord&255u)>>2);
    uint32_t bits=at<s->sizeInBytes/4u ? s->alias[at] : 0;
    float result;
    memcpy(&result,&bits,sizeof result);
    return result;
}

// One exact candidate FragCoord. This models the resource-coordinate transform,
// not raster coverage or sample positions. Ambiguous edge cases fail closed.
static inline bool g3_gaia_d2_axis(float f,float scale,float offset,unsigned scene,unsigned logicalScene,
                                 unsigned physicalImage,unsigned logicalImage,bool remap,unsigned *out) {
    if(!out || !logicalScene || !physicalImage || !isfinite(f) || !isfinite(scale) || !isfinite(offset))
        return false;
    float ratio=(float)logicalScene/(scene ? scene : logicalScene);
    float q=fmaf(scale,f*ratio,offset);
    if(!isfinite(q) || q<0 || q>=2147483648.f) return false;
    float sample=truncf(q);
    if(remap) sample=floorf((sample+0.5f)*((float)physicalImage/(logicalImage ? logicalImage : 1u)));
    if(!isfinite(sample) || sample<0 || sample>=physicalImage) return false;
    *out=(unsigned)sample;
    return true;
}

static inline bool g3_gaia_d2_texel(const G3GaiaD2Input *s,float fx,float fy,unsigned width,unsigned height,
                                  unsigned *px,unsigned *py) {
    if(!s || !px || !py || px==py || ((s->offsetWord&255u)>>2)+7u>=40u) return false;
    unsigned x,y;
    if(!g3_gaia_d2_axis(fx,g3_gaia_d2_constant(s,4),g3_gaia_d2_constant(s,6),s->scene&65535u,
                       s->logicalScene&65535u,width,s->logicalSlot3&65535u,s->logicalSlot3!=0,&x) ||
       !g3_gaia_d2_axis(fy,g3_gaia_d2_constant(s,5),g3_gaia_d2_constant(s,7),s->scene>>16,
                       s->logicalScene>>16,height,s->logicalSlot3>>16,s->logicalSlot3!=0,&y)) return false;
    *px=x; *py=y; return true;
}
#endif

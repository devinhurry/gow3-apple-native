// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/AirFit43Pixels.h"
#include <assert.h>
static uint32_t full[1024*768],inner[1024*576];
int main(void) {
    size_t visible=0;
    for(size_t i=0;i<1024*768;++i) full[i]=0xff000000;
    for(size_t i=0;i<1024*576;++i)inner[i]=0xff000000;
    assert(g3Fit43Pixels(full,inner,&visible)==G3Fit43Dim && !visible);
    for(size_t i=0;i<1024*576;i++) inner[i]=0xff000000|((unsigned)i+1);
    memcpy(full+1024*96,inner,sizeof(inner));
    assert(g3Fit43Pixels(full,inner,&visible)==G3Fit43OK && visible==1024*576);
    full[1024*96]^=1;
    assert(g3Fit43Pixels(full,inner,&visible)==G3Fit43Interior);
    full[1024*96]^=1; full[1024*672]=0;
    assert(g3Fit43Pixels(full,inner,&visible)==G3Fit43Bars);
    return 0;
}

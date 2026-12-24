// SPDX-License-Identifier: GPL-2.0-or-later
#define _POSIX_C_SOURCE 200809L
#include "NativePlayDefaults.h"
#include <assert.h>
#include <string.h>
int main(void) {
    unsetenv("G3_TEXTURE_USAGE");
    unsetenv("DM_NVN_PASS_SPLIT");
    unsetenv("PS4_GNM_CP_QOS");
    assert(g3InstallMobilePlayDefaults());
    assert(!strcmp(getenv("G3_TEXTURE_USAGE"),"exact-color"));
    assert(!strcmp(getenv("DM_NVN_PASS_SPLIT"),"64"));
    assert(!strcmp(getenv("PS4_GNM_CP_QOS"),"1"));
    assert(!setenv("G3_TEXTURE_USAGE","adaptive",1));
    assert(!setenv("DM_NVN_PASS_SPLIT","256",1));
    assert(!setenv("PS4_GNM_CP_QOS","0",1));
    assert(g3InstallMobilePlayDefaults());
    assert(!strcmp(getenv("G3_TEXTURE_USAGE"),"adaptive"));
    assert(!strcmp(getenv("DM_NVN_PASS_SPLIT"),"256"));
    assert(!strcmp(getenv("PS4_GNM_CP_QOS"),"0"));
    assert(!setenv("G3_TEXTURE_USAGE","",1));
    assert(g3InstallMobilePlayDefaults());
    assert(!strcmp(getenv("G3_TEXTURE_USAGE"),""));
}

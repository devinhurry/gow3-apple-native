// SPDX-License-Identifier: GPL-2.0-or-later
#define _POSIX_C_SOURCE 200809L
#define G3_NATIVE_DEFAULTS_TEST 1
#include "NativePlayDefaults.h"
#include <assert.h>
#include <string.h>
// Exercise the actual one-shot vendor reader used by Replay (unrelated
// segment state is inert here), not just the environment string.
#include <stdint.h>
static unsigned g_cb,g_cut_copy,g_rt_merged;
static uint64_t g_stat_draw,g_cut_draw0;
#define MLOG(...) ((void)0)
#include "third_party/nxnative/dm/gfx/nvn/cut_policy.inc"
int main(int argc,char **argv) {
    (void)argv;
    unsetenv("G3_TEXTURE_USAGE");
    unsetenv("DM_NVN_PASS_SPLIT");
    unsetenv("PS4_GNM_CP_QOS");
    if (argc>1) assert(!setenv("DM_NVN_PASS_SPLIT","256",1));
    assert(g3InstallMobilePlayDefaults());
    assert(pass_split_draws()==(argc>1 ? 256 : 64));
    assert(!sub_cut_ready() && cut_busy_limit()==1 && pass_split_max()==2);
    assert(!strcmp(getenv("G3_TEXTURE_USAGE"),"exact-color"));
    assert(!strcmp(getenv("DM_NVN_PASS_SPLIT"),argc>1 ? "256" : "64"));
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
    assert(!setenv("DM_NVN_PASS_SPLIT","127",1));
    assert(pass_split_draws()==(argc>1 ? 256 : 64)); // only first read is effective
}

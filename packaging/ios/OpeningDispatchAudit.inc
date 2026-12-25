// SPDX-License-Identifier: GPL-2.0-or-later
#include "OpeningDispatchAudit.h"
#include <time.h>

extern unsigned g3ShadowScoutOutput(void);
static unsigned g3OpeningDispatchSequence;
static unsigned g3OpeningDispatchSlow;
static int g3OpeningDispatchEnabled;

static void g3_opening_dispatch_configure(void) {
    const char *scout=getenv("G3_SHADOW_FEET_CENSUS");
    const char *audit=getenv("G3_SHADOW_OPENING_DISPATCH");
    g3OpeningDispatchEnabled=scout && !strcmp(scout,"1") && audit && !strcmp(audit,"1");
}

static void rc_call(BbCpu *cpu, uint64_t target, uint64_t next) {
    unsigned frame=0;
    if (!g3OpeningDispatchEnabled || next<recomp_image_base || next-recomp_image_base!=0x1ea777 ||
        !g3OpeningDispatchSelected(recomp_image_base,next,frame=g3ShadowScoutOutput())) {
        g3_opening_original_rc_call(cpu,target,next);
        return;
    }
    const unsigned seq=__atomic_add_fetch(&g3OpeningDispatchSequence,1,__ATOMIC_RELAXED);
    const uint64_t relative=target>=recomp_image_base && target-recomp_image_base<UINT64_C(0x40000000)
        ? target-recomp_image_base : UINT64_MAX;
    const uint64_t start=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if (seq<=8)
        fprintf(stderr,"opening-dispatch op=begin seq=%u output=%u guest_target_offset=%llx mono_ns=%llu\n",
                seq,frame,(unsigned long long)relative,(unsigned long long)start);
    g3_opening_original_rc_call(cpu,target,next);
    const uint64_t ns=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)-start;
    unsigned slow=seq>8 && ns>=50000000 ?
        __atomic_add_fetch(&g3OpeningDispatchSlow,1,__ATOMIC_RELAXED) : 0;
    if (seq<=8 || (slow && slow<=8))
        fprintf(stderr,"opening-dispatch op=end seq=%u output=%u guest_target_offset=%llx duration_ns=%llu slow_row=%u\n",
                seq,g3ShadowScoutOutput(),(unsigned long long)relative,(unsigned long long)ns,slow);
}

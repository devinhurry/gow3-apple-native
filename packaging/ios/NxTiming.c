// SPDX-License-Identifier: GPL-2.0-or-later
#include "NxTiming.h"
#include "MobileLog.h"
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>

#define LOG(...) g3_mobile_log("[dm] " __VA_ARGS__)
#include "third_party/nxnative/dm/gfx/nvn/timing_state.inc"

_Atomic(uint64_t) g3NxTotals[NxCount];
#define MLOG(...) g3_mobile_log("[dm] [nvn-mtl] " __VA_ARGS__)
#include "third_party/nxnative/dm/gfx/nvn/present_gpu_note.inc"
// nxnative serializes writers with its present-queue mutex. G3 uses a
// dedicated feedback-only lock; guest and UI threads never take it.
void g3NxPresentGPU(double seconds) {
    static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mutex); present_gpu_note(seconds,0); pthread_mutex_unlock(&mutex);
}
static uint64_t prevPSO[NxCount];
// Source: nvn_mtl.m::mtl_pso_line. Report the corresponding clauses only.
// The GNM renderer has neither NVN specializations nor predictive stand-ins.
static void mtl_pso_line(char *o,size_t n) {
    uint64_t d[NxCount];
    for (int i=0;i<NxCount;i++) {
        uint64_t v=atomic_load_explicit(&g3NxTotals[i],memory_order_relaxed);
        d[i]=v-prevPSO[i]; prevPSO[i]=v;
    }
    snprintf(o,n,"on the submit thread pipelines %.1f ms; all threads: archive lookups found %llu / %.1f ms, found none %llu / %.1f ms",
             d[NxSubmitPsoNs]/1e6,d[NxHit],d[NxHitNs]/1e6,d[NxMiss],d[NxMissNs]/1e6);
    if (d[NxComputeHit] || d[NxComputeBuilt]) {
        size_t end=strlen(o);
        snprintf(o+end,n-end,"; compute pipelines from this device's archive %llu, built %llu (%.1f ms looking up, %.1f ms building)",
                 d[NxComputeHit],d[NxComputeBuilt],d[NxComputeLookNs]/1e6,d[NxComputeBuildNs]/1e6);
    }
}
static double target;
static double mtl_fps_target(void) { return target; }
static void tsummary(uint64_t frame) {
#include "third_party/nxnative/dm/gfx/nvn/timing_rows.inc"
}

extern int dm_thermal_now(void);
#define now_ns g3NxNow
static void power_line(uint64_t frame,uint64_t generation) {
    static uint64_t pt,pe,pcpu,pp,piw,ppw,pg,pf,previousGen;
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
#include "third_party/nxnative/dm/gfx/nvn/power_snapshot.inc"
    if (pt && t>pt && frame>pf && generation==previousGen) {
        double s=(t-pt)/1e9, nf=(double)(frame-pf);
        // No Switch-priority guest yield accounting exists on this renderer.
        LOG("[nvn] power up to frame %llu: CPU energy %.2f W, %.1f mJ per frame (%.1f fps); CPU %.0f%% (100 = one core), %.0f%% of it on performance cores; wakeups %.0f/s (out of platform idle %.0f); GPU %.1f ms/s; thermal %d", frame,
            (e-pe)/1e9/s,(e-pe)/1e6/nf,nf/s,(cpu-pcpu)/1e7/s,cpu>pcpu ? 100.0*(double)(p-pp)/(double)(cpu-pcpu) : 0,
            (iw-piw)/s,(idw-ppw)/s,(g-pg)/1e6/s,dm_thermal_now());
    }
    pt=t; pe=e; pcpu=cpu; pp=p; piw=iw; ppw=idw; pg=g; pf=frame; previousGen=generation;
}
// Only the existing serial VideoOut queue calls this after releasing its
// flip lock. The timestamps were taken at guest SubmitFlip, before enqueue;
// replay speed, MTKView redraws and callbacks cannot create extra samples.
void g3NxFrame(uint64_t acceptedNs,uint64_t frame,uint64_t generation,unsigned hold) {
    static uint64_t prev_in,prev_frame,session,epoch;
    if (!frame || !hold) return;
    if (generation!=session || frame<=prev_frame) {
        memset(g_tn,0,sizeof g_tn);
        prev_in=0; session=generation; ++epoch;
    }
    target=60.0/hold;
    if (prev_in && acceptedNs>=prev_in) tpush(0,(acceptedNs-prev_in)/1e6);
    prev_in=acceptedNs; prev_frame=frame;
    if (frame % TWIN == 0) { tsummary(frame); power_line(frame,epoch); }
}

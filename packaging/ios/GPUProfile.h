// SPDX-License-Identifier: GPL-2.0-or-later
// Mac diagnostics only. GNM has one serial replay producer. A job (the CP
// submission), not a display tick, is the unit of the nxnative frame index.
#pragma once
static id<MTLDevice> g3ProfileDevice;
static id<MTLSharedEvent> g_ev;
static uint64_t g_fence;
static int g_seg_work;
#define g_dev g3ProfileDevice
#define MLOG(fmt,...) fprintf(stderr,"[dm] [nvn-mtl] " fmt "\n",##__VA_ARGS__)
// No NVN frame ledger. Keep its optional minimum filter on the measured
// span and encoder sum. Actual GPU feedback is reported by profileFrame.
#define mtl_gpu_ms(frame) 0.0
#include "third_party/nxnative/dm/gfx/nvn/gpuprof.inc"
#undef mtl_gpu_ms
#undef MLOG
#undef g_dev

void g3ProfileStart(id encoder, char kind, MTL4RenderPassDescriptor *desc) {
    if (!g3ProfileDevice) return;
    if (kind=='R') ++g_stat_pass;
    gp_begin(encoder,kind,desc);
}
void g3ProfileEnd(id encoder,unsigned draws,char kind) {
    if (!g3ProfileDevice) return;
    g_stat_draw+=draws;
    g_gp_disp+=kind=='C';
    g_gp_copies+=kind=='B';
    gp_end(encoder);
}

static void g3ProfileSeal(uint64_t fence) {
    if (!g3ProfileDevice) return;
    g_fence=fence;
    ++g_cur_frame;
    // The original default range mode uses an NVN frame callback.
    // At a GNM job boundary use the same event path as periodic mode.
    long every=g_gp_every;
    if (!every) g_gp_every=1;
    gp_periodic_finish();
    g_gp_every=every;
    g_seg=0;
}

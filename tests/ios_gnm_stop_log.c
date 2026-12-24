// SPDX-License-Identifier: GPL-2.0-or-later
// Native ARM64 fixture: real Submit -> CommandStream -> MobileLog with no
// guest executable, renderer, disk archive, or iPhone required.
#include "Bootstrap.h"
#include "MobileLog.h"
#include "runtime.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int32_t g3_submit(uint32_t,const uint32_t **,const uint32_t *,
                         const uint32_t **,const uint32_t *);
extern int32_t g3_submit_done(void);
_Thread_local bool g3PS4ComputeEncoderOpen;
static _Atomic(const char *) posted;
static bool rejectSeal;
static uint64_t query[16];
static const uint32_t badRegister[]={0x80000000,0xc0016900,0x400,0x12345678};

void gow3_ios_post_stop(const char *reason) { atomic_store(&posted,reason); }
int gow3_ios_stopping(void) { return atomic_load(&posted)!=NULL; }
_Noreturn void gow3_ios_stop(const char *reason) { (void)reason; abort(); }
_Noreturn void gow3_ios_missing(const char *reason) { (void)reason; abort(); }
int gow3_ios_flush(int mode) { return !rejectSeal || mode!=G3_SEAL; }
int gow3_ios_draw(const G3Draw *draw) { (void)draw; abort(); }
int gow3_ios_checked_pair(uint64_t vs,uint64_t ps) { (void)vs; (void)ps; abort(); }
int gow3_ios_dma(G3Dma dma) { (void)dma; abort(); }
int gow3_ios_release(G3Release event) { (void)event; abort(); }
int gow3_ios_query(uintptr_t address,int predicate) { return address==(uintptr_t)query && !predicate; }
void gow3_ios_eop(void) { abort(); }
uint64_t runtime_read_tsc(void) { abort(); }
uint64_t runtime_tsc_frequency(void) { abort(); }
int runtime_memory_is_mapped(uintptr_t address,uint64_t size) {
    return address!=0 && (address!=(uintptr_t)query || size<=sizeof(query));
}
void runtime_memory_read_backing(uintptr_t address,void *dst,uint64_t size) {
    assert(runtime_memory_is_mapped(address,size));
    memcpy(dst,(const void *)address,size);
}
int runtime_memory_write_backing_tracked(uintptr_t a,const void *p,uint64_t n,uint64_t *physical) {
    (void)a; (void)p; (void)n; (void)physical;
    return 0;
}

static void submit(const uint32_t *words,uint32_t bytes) {
    assert(g3_submit(1,&words,&bytes,NULL,NULL)==0);
    assert(g3_submit_done()==0);
    (void)g3_submit(0,NULL,NULL,NULL,NULL); // existing serial retirement boundary
}

int main(int argc,char **argv) {
    assert(argc==3 && g3_mobile_log_start(argv[1]) && g3_mobile_log_capture_stdio());
    assert(!setenv("G3_METAL_STATS","0",1));
    const uint32_t good[]={0x80000000};
    submit(good,sizeof(good));
    assert(!atomic_load(&posted));
    const char *expected;
    if (!strcmp(argv[2],"packet")) {
        submit(badRegister,sizeof(badRegister));
        expected="GNM register range";
    } else if (!strcmp(argv[2],"indirect")) {
        uintptr_t ptr=(uintptr_t)badRegister;
        // One finished DCB run, then an indirect run whose failing packet is
        // at dword 1 in that IB, not dword 1 in the submission.
        const uint32_t indirect[]={0x80000000,0xc0023f00,(uint32_t)ptr,(uint32_t)(ptr>>32),4};
        submit(indirect,sizeof(indirect));
        expected="GNM register range";
    } else if (!strcmp(argv[2],"walk")) {
        const uint32_t truncated[]={0x80000000,0xc0126900};
        submit(truncated,sizeof(truncated));
        expected="GNM truncated DCB";
    } else if (!strcmp(argv[2],"query")) {
        uintptr_t ptr=(uintptr_t)query;
        const uint32_t begin[]={0xc0024600,0x139,(uint32_t)ptr,(uint32_t)(ptr>>32)};
        submit(begin,sizeof(begin));
        expected="GNM unfinished visibility query";
    } else if (!strcmp(argv[2],"submit")) {
        rejectSeal=true;
        submit(good,sizeof(good));
        expected="Metal 4 submission completion";
    } else if (!strcmp(argv[2],"writeback")) {
        assert(!gow3_ios_publish((G3Release){1,0,1,0},NULL));
        assert(!gow3_ios_publish((G3Release){1,0,1,0},NULL));
        expected="GNM completion writeback";
    } else {
        assert(!strcmp(argv[2],"privacy"));
        const G3GnmStop bogus={G3_GNM_PACKET,123,99,0x69,true};
        g3_mobile_log_gnm_stop(&bogus,"GNM register range\n/private/token\001",77);
        fputs("GNM worker stopped: GNM register range\001/private/token\n",stderr);
        expected=NULL;
    }
    if (expected) assert(atomic_load(&posted) && !strcmp(atomic_load(&posted),expected));
    else assert(!atomic_load(&posted));
    g3_mobile_log("fixture stop observed");
    // Test the live log before exit/implicit stdio cleanup.
    for (;;) pause();
}

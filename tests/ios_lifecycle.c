// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/MobileLifecycle.h"
#include "../packaging/ios/MobileLog.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static _Atomic bool entered, holding;
static uint64_t ticket;
static void slice(void) { struct timespec t={0,2000000}; nanosleep(&t,NULL); }
static void *producer(void *unused) {
    (void)unused;
    entered=true;
    assert(g3_mobile_begin_gpu(true,&ticket));
    holding=true;
    return NULL;
}

int main(int argc,char **argv) {
    assert(argc==2 && g3_mobile_log_start(argv[1]));
    assert(!g3_mobile_state().active && !g3_mobile_begin_gpu(false,NULL));
    assert(g3_mobile_set_active(true) && !g3_mobile_set_active(true));
    uint64_t first;
    assert(g3_mobile_begin_gpu(false,&first));
    assert(g3_mobile_state().gpuPending==1);
    assert(g3_mobile_set_active(false) && !g3_mobile_set_active(false));
    assert(!g3_mobile_begin_gpu(false,NULL) && g3_mobile_state().gpuPending==1);
    uint64_t frozen=g3_mobile_active_ns();
    pthread_t thread;
    assert(!pthread_create(&thread,NULL,producer,NULL));
    for (unsigned i=0;i<500 && !entered;++i) slice();
    assert(entered);
    slice();
    assert(!holding && frozen==g3_mobile_active_ns());
    g3_mobile_end_gpu(); // old feedback drains only its own ticket
    assert(!g3_mobile_state().gpuPending && !holding);
    g3_mobile_presented(first); // inactive/stale timestamps are ignored
    assert(!g3_mobile_state().firstFrame);
    assert(g3_mobile_set_active(true));
    assert(!pthread_join(thread,NULL));
    assert(holding && ticket!=first && g3_mobile_state().gpuPending==1);
    g3_mobile_presented(first);
    assert(!g3_mobile_state().firstFrame);
    g3_mobile_presented(ticket);
    g3_mobile_presented(ticket);
    assert(g3_mobile_state().firstFrame==ticket);
    assert(g3_mobile_set_active(false));
    g3_mobile_end_gpu();
    assert(g3_mobile_set_active(true));
    uint64_t next;
    assert(g3_mobile_begin_gpu(false,&next) && next!=ticket);
    g3_mobile_presented(ticket);
    assert(g3_mobile_state().firstFrame==ticket);
    g3_mobile_presented(next);
    assert(g3_mobile_state().firstFrame==next);
    g3_mobile_end_gpu();
    assert(!g3_mobile_state().gpuPending);
    g3_mobile_log("sanitized %s","line\nline\rline\tline");
    char message[380]; memset(message,'x',sizeof(message)-1); message[sizeof(message)-1]=0;
    if (strstr(argv[1],"rollover")) {
        for (int i=0;i<1800;++i) g3_mobile_log("bounded %s",message);
        g3_mobile_log("last-entry");
    }
    return 0;
}

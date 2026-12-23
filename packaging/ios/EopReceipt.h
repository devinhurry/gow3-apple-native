// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <TargetConditionals.h>
#if TARGET_OS_IOS || defined(G3_HOST_EOP_PROBE)
#define G3_TRACK_GUEST_EOP 1
#else
#define G3_TRACK_GUEST_EOP 0
#endif
#if G3_TRACK_GUEST_EOP || defined(G3_TEST_EOP_ORDER)
#include "EopWriter.h"
#include <stdbool.h>
// Set during renderer preparation before guest threads are started.
extern bool g3EopTraceEnabled;
// job is an ingress ordinal, not a completed-job or storage-generation fence.
uint64_t g3WorkerIngressJob(void);
uint64_t g3CurrentIngress(void);
void g3ObservedWorkerState(uint64_t *retired,uint64_t *open);
void g3EopPublishingWriter(G3ObservedWriter w);
G3ObservedWriter g3TakeWaitedEop(void);
void g3BindObservedSlot(unsigned slot);
void g3NoteObservedSlot(unsigned slot,uint64_t job);
G3ObservedWriter g3CaptureObserved(uint64_t job);
int g3MatchObserved(G3ObservedWriter w,int slot);
#endif

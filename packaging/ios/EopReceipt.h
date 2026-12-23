// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <TargetConditionals.h>
#if TARGET_OS_IOS || defined(G3_TEST_EOP_ORDER)
#include <stdint.h>
// job is an ingress ordinal, not a completed-job or storage-generation fence.
uint64_t g3WorkerIngressJob(void);
void g3EopPublishingJob(uint64_t job);
uint64_t g3TakeWaitedEop(void);
#endif

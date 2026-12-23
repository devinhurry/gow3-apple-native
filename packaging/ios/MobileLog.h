// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <TargetConditionals.h>
#include <stdbool.h>
#if TARGET_OS_IOS || defined(G3_MOBILE_TEST)
// Log only fixed diagnostic text, states and numeric status codes, not
// guest messages, paths, NSError userInfo, inputs or raw GPU trace data.
bool g3_mobile_log_start(const char *documents);
bool g3_mobile_log_capture_stdio(void);
void g3_mobile_log_flush(void);
void g3_mobile_log_guest_stop(const char *reason);
void g3_mobile_log(const char *format, ...) __attribute__((format(printf,1,2)));
#endif

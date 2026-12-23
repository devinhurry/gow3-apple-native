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
// Best effort only, called for uncaught Objective-C exceptions, not from signals.
void g3_mobile_log_uncaught_objc(void);
// Public report fields are produced only from known host enums and shader IDs.
const char *g3_mobile_known_stop(const char *reason);
void g3_mobile_shader_failure(bool fragment,unsigned long long program,const char *reason,const char *detail);
void g3_mobile_compute_failure(unsigned long long program,bool wrongStage);
void g3_mobile_indexed_resource_failure(bool fragment,unsigned long long vs,unsigned long long ps,
                                        unsigned variant,unsigned line,unsigned op,unsigned index,int expected,int actual);
void g3_mobile_shader_reset(void);
void g3_mobile_shader_report(char *out,unsigned capacity);
void g3_mobile_log_guest_stop(const char *reason);
// Complete fixed-format host summary ONLY; never pass a stdio/guest line.
void g3_mobile_log_summary(const char *line);
void g3_mobile_log(const char *format, ...) __attribute__((format(printf,1,2)));
#endif

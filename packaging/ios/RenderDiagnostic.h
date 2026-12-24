// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <string.h>

// The first failure of each shader stage is retained for the current boot.
void g3_render_shader_failure(bool fragment,unsigned long long program,const char *reason,const char *detail);
void g3_render_compute_failure(unsigned long long program,bool wrongStage);
void g3_render_indexed_resource_failure(bool fragment,unsigned long long vs,unsigned long long ps,
                                        unsigned variant,unsigned line,unsigned op,unsigned index,int expected,int actual);
void g3_render_shader_reset(void);
void g3_render_shader_report(char *out,unsigned capacity);

static inline bool g3_render_readback_enabled(const char *value) { return value && !strcmp(value,"1"); }

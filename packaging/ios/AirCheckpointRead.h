// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {uint64_t prefix; bool complete;} G3CheckpointRead;
static inline bool g3CheckpointRead(G3CheckpointRead *s,uint64_t n,int64_t at,int64_t read) {
    if(!s || s->complete || !n || at<0 || read<=0 ||
       (uint64_t)at>s->prefix || (uint64_t)at>=n || (uint64_t)read>n-(uint64_t)at)return false;
    uint64_t end=(uint64_t)at+(uint64_t)read;
    if(end>s->prefix)s->prefix=end;
    if(s->prefix!=n)return false;
    s->complete=true;
    return true;
}

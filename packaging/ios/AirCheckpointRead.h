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

/* Keep the original narrow lab root; accept only a single dedicated
 * capture directory under the new project build root. */
#include <string.h>
static inline bool g3AirCheckpointIsolatedPath(const char *path) {
    static const char old[]="/Volumes/Example/GOW3/_wide-air-recovery/";
    static const char build[]="/Volumes/Example/GOW3/_build/capture43-gaia-headless-native-";
    static const char leaf[]="/User/savedata/1/CUSA01740/AUTOSAVE/SAVEDATA";
    if(!path)return false;
    const char *suffix;
    if(!strncmp(path,old,sizeof(old)-1))suffix=path+sizeof(old)-1;
    else if(!strncmp(path,build,sizeof(build)-1))suffix=path+sizeof(build)-1;
    else return false;
    const char *p=suffix;
    for(;*p && *p!='/';p++)
        if(!(*p=='-' || (*p>='0' && *p<='9') || (*p>='a' && *p<='z')))return false;
    return p!=suffix && !strcmp(p,leaf);
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "MobileLog.h"
#if TARGET_OS_IOS || defined(G3_MOBILE_TEST)
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { LIMIT = 256*1024 };
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static int folder=-1, logfd=-1;
static size_t size;

static bool rotate(void) {
    if (logfd>=0) close(logfd);
    logfd=-1;
    struct stat st;
    if (fstatat(folder,"log.txt",&st,AT_SYMLINK_NOFOLLOW)==0) {
        if (!S_ISREG(st.st_mode) || st.st_nlink!=1) return false;
        if (renameat(folder,"log.txt",folder,"log.prev.txt")) return false;
    } else if (errno!=ENOENT) return false;
    logfd=openat(folder,"log.txt",O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    size=0;
    return logfd>=0;
}

bool g3_mobile_log_start(const char *documents) {
    pthread_mutex_lock(&lock);
    if (folder<0 && documents) {
        folder=open(documents,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if (folder>=0 && !rotate()) { close(folder); folder=-1; }
    }
    bool ok=logfd>=0;
    pthread_mutex_unlock(&lock);
    return ok;
}

void g3_mobile_log(const char *format,...) {
    char message[400], line[468];
    va_list args;
    va_start(args,format);
    vsnprintf(message,sizeof(message),format,args);
    va_end(args);
    for (char *p=message;*p;++p) if ((unsigned char)*p<32 || *p==127) *p=' ';
    time_t wall=time(NULL);
    struct tm utc;
    gmtime_r(&wall,&utc);
    char date[32];
    strftime(date,sizeof(date),"%Y-%m-%dT%H:%M:%SZ",&utc);
    int n=snprintf(line,sizeof(line),"%s %s\n",date,message);
    if (n<=0 || (size_t)n>=sizeof(line)) return;
    pthread_mutex_lock(&lock);
    if (logfd>=0 && (size+n<=LIMIT || rotate())) {
        size_t sent=0;
        while (sent<(size_t)n) {
            ssize_t r=write(logfd,line+sent,(size_t)n-sent);
            if (r<0 && errno==EINTR) continue;
            if (r<=0) break;
            sent+=(size_t)r;
        }
        size+=sent;
    }
    pthread_mutex_unlock(&lock);
}
#endif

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

enum { LIMIT = 256*1024, SUMMARY_LIMIT=1023 };
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static int folder=-1, logfd=-1;
static size_t size;
// Darwin public stdio streams. Install once from main before UIKit starts.
// fd 1/2 and the OS crash handlers remain untouched.
typedef struct {
    char partial[768];
    unsigned used;
    bool overflow;
    const char *name;
} G3MobileStream;
static G3MobileStream output={.name="stdout"}, errors={.name="stderr"};
static FILE *captured_stdout,*captured_stderr;
static unsigned categoryCounts[12];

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

static void writeMessage(const char *message) {
    char line[SUMMARY_LIMIT+40];
    time_t wall=time(NULL);
    struct tm utc;
    if (!gmtime_r(&wall,&utc)) return;
    char date[32];
    if (!strftime(date,sizeof(date),"%Y-%m-%dT%H:%M:%SZ",&utc)) return;
    int n=snprintf(line,sizeof(line),"%s %s\n",date,message);
    if (n<=0 || (size_t)n>=sizeof(line)) return;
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
}

void g3_mobile_log_summary(const char *line) {
    size_t n=strnlen(line,SUMMARY_LIMIT+1);
    if (n>SUMMARY_LIMIT) return;
    // The only callers build fixed-format summaries and known labels.
    for (size_t i=0;i<n;i++)
        if ((unsigned char)line[i]<32 || line[i]==127) return;
    pthread_mutex_lock(&lock);
    writeMessage(line);
    pthread_mutex_unlock(&lock);
}

void g3_mobile_log_uncaught_objc(void) {
    // Avoid deadlocking if the failure interrupted logging itself. Do not
    // touch stdio buffers, exception objects or the native crash reporter.
    if (pthread_mutex_trylock(&lock)!=0) return;
    writeMessage("fatal-objc-uncaught see-system-crash-report");
    pthread_mutex_unlock(&lock);
}

void g3_mobile_log(const char *format,...) {
    char message[400];
    va_list args;
    va_start(args,format);
    vsnprintf(message,sizeof(message),format,args);
    va_end(args);
    for (char *p=message;*p;++p) if ((unsigned char)*p<32 || *p==127) *p=' ';
    pthread_mutex_lock(&lock);
    writeMessage(message);
    pthread_mutex_unlock(&lock);
}

// The upstream console is plain stderr. GOW3's stdout carries VideoOut and
// runtime state too, but either stream can contain guest/user paths or
// arbitrary text. Reconstruct only known, useful numeric host records.
// New textual categories must be exact labels, never raw suffixes.
const char *g3_mobile_known_stop(const char *s) {
    static const char *const labels[]={
        "GNM WAIT_REG_MEM","GNM DMA_DATA","GNM DRAW_INDEX_2","GNM DRAW_INDEX_AUTO",
        "GNM EVENT_WRITE","GNM EVENT_WRITE_EOP","GNM EVENT_WRITE_EOS","GNM SET_PREDICATION",
        "GNM ZPASS_DONE","GNM DISPATCH_DIRECT","GNM register range","GNM malformed packet",
        "GNM opcode","GNM depth target","GNM color mask","GNM indexed state","GNM index range",
        "GNM render state","GNM vertex buffer","GNM texture allocation","GNM texture format",
        "GNM post-processing","GNM RG16F reduction","GNM multiple render targets",
        "Metal 4 render pass completion","Metal 4 indexed triangles","Metal 4 depth clear",
        "Metal 4 ambient light","Metal 4 volume lighting","Metal 4 image transfer",
        "Metal 4 depth barrier","Metal 4 draw failed","Metal 4 completion failed",
        "Runtime already started","Guest data path too long","Unable to mount romfs.img",
        "Unable to read SHELL.WAD through /app0","Unknown import","Unresolved import",
        "End of bounded run","Preview complete","Metal 4 scanout failed","Metal 4 scanout copy failed",
        "Metal 4 queue feedback error","Metal 4 presentation failed","Metal 4 VideoOut allocation failed",
        "Metal 4 VideoOut ring texture allocation failed","Metal 4 VideoOut ring allocator allocation failed",
        "Missing VideoOut buffer attributes","VideoOut format or memory unavailable","Missing compiled entry point",
        "Guest requested exit during initialization","Guest exited during startup","Unsupported guest exception unwinding",
        "Unable to recycle guest memory","Insufficient space for the game memory pool",
        "Insufficient virtual address space for the game memory pool","GNM completion writeback",
        "GNM constant commands","GNM memory allocation","Metal 4 GPU failure",
        NULL
    };
    if (s) for (unsigned i=0;labels[i];++i) if (!strcmp(s,labels[i])) return labels[i];
    return "unclassified";
}

// Capture the FIRST failure per stage for the current boot. Never expose register dumps.
static pthread_mutex_t shaderLock=PTHREAD_MUTEX_INITIALIZER;
static struct { bool set; unsigned long long program; const char *reason,*detail; } shaderStage[3];
static struct { bool set, fragment; unsigned long long vs,ps; unsigned variant,line,op,index; int expected,actual; } indexedFailure;
void g3_mobile_indexed_resource_failure(bool fragment,unsigned long long vs,unsigned long long ps,
                                        unsigned variant,unsigned line,unsigned op,unsigned index,int expected,int actual) {
    pthread_mutex_lock(&shaderLock);
    if (!indexedFailure.set) {
        indexedFailure=(__typeof__(indexedFailure)){true,fragment,vs,ps,variant,line,op,index,expected,actual};
    }
    pthread_mutex_unlock(&shaderLock);
}
void g3_mobile_shader_reset(void) {
    pthread_mutex_lock(&shaderLock); memset(shaderStage,0,sizeof(shaderStage)); memset(&indexedFailure,0,sizeof(indexedFailure)); pthread_mutex_unlock(&shaderLock);
}
void g3_mobile_shader_failure(bool fragment,unsigned long long program,const char *reason,const char *detail) {
    static const char *const reasons[]={"missing-program","missing-layout","layout-rejected",NULL};
    static const char *const details[]={"malformed-layout","descriptor-unmapped","attribute-unmapped","no-layout-to-decode",NULL};
    const char *r="unclassified",*d=NULL;
    for(unsigned n=0;reasons[n];n++) if(reason && !strcmp(reason,reasons[n])) r=reasons[n];
    for(unsigned n=0;details[n];n++) if(detail && !strcmp(detail,details[n])) d=details[n];
    unsigned i=fragment?1:0; pthread_mutex_lock(&shaderLock);
    if (!shaderStage[i].set) { shaderStage[i].program=program; shaderStage[i].reason=r; shaderStage[i].detail=d; shaderStage[i].set=true; }
    pthread_mutex_unlock(&shaderLock);
}
void g3_mobile_compute_failure(unsigned long long program,bool wrongStage) {
    pthread_mutex_lock(&shaderLock);
    if (!shaderStage[2].set) {
        shaderStage[2].program=program;
        shaderStage[2].reason=wrongStage ? "wrong-stage" : "missing-program";
        shaderStage[2].set=true;
    }
    pthread_mutex_unlock(&shaderLock);
}
void g3_mobile_shader_report(char *out,unsigned capacity) {
    if (!out || !capacity) return;
    pthread_mutex_lock(&shaderLock); out[0]=0;
    for(unsigned i=0;i<3;i++) if(shaderStage[i].set) {
        size_t k=strlen(out); const char *detail=shaderStage[i].detail;
        snprintf(out+k,capacity-k,"\n%s: %016llx (%s%s%s)",i==2?"compute":i==1?"fragment":"vertex",shaderStage[i].program,shaderStage[i].reason,detail?"; ":"",detail?detail:"");
    }
    if (indexedFailure.set) {
        const char *op=indexedFailure.op==1 ? "texture-type" : indexedFailure.op==2 ? "resource-binding" : "binding-setup";
        size_t k=strlen(out);
        snprintf(out+k,capacity-k,"\nindexed-bind: variant=%u op=%s binding=%u expected=%d actual=%d location=Geometry.inc:%u"
                 "\nstage=%s vs=%016llx ps=%016llx",indexedFailure.variant,op,indexedFailure.index,
                 indexedFailure.expected,indexedFailure.actual,indexedFailure.line,
                 indexedFailure.fragment ? "fragment" : "vertex",indexedFailure.vs,indexedFailure.ps);
    }
    pthread_mutex_unlock(&shaderLock);
}

void g3_mobile_log_guest_stop(const char *reason) {
    unsigned code;
    if (reason && sscanf(reason,"Guest exception 0x%8x",&code)==1)
        g3_mobile_log("guest-stop exception=%#x",code);
    else
        g3_mobile_log("guest-stop reason=%s",g3_mobile_known_stop(reason));
}

static void emitCaptured(G3MobileStream *s) {
    if (!s->used || s->overflow) return;
    s->partial[s->used]=0;
    const char *line=s->partial;
    char message[300], value[222];
    unsigned a,b,c,d,e,f;
    unsigned long long address,count,bindings;
    int status, slot;
    long long arg;
    unsigned category;
    const char *stop="GNM worker stopped: ";
    const char *unsupported="STOP: first unsupported PS4 import: ";
    const char *index=strrchr(line,'(');
    if (!strncmp(line,stop,strlen(stop))) {
        category=0;
        snprintf(value,sizeof(value),"gnm-worker-stop reason=%s",g3_mobile_known_stop(line+strlen(stop)));
    } else if (sscanf(line,"GNM timeout at 0x%16llx cmd=%8x value=%8x mask=%8x ref=%8x",&address,&a,&b,&c,&d)==5) {
        category=1;
        // Register/label address and current raw guest value are not needed.
        snprintf(value,sizeof(value),"gnm-wait-timeout command=%#x mask=%#x",a,c);
    } else if (sscanf(line,"GNM: unsupported opcode %8x at %9u",&a,&b)==2) {
        category=2;
        snprintf(value,sizeof(value),"gnm-unsupported opcode=%#x packetOffset=%u",a,b);
    } else if (sscanf(line,"iOS VideoOut: %9u render targets %9ux%9u, pitch %9u, format 0x%8x, tiling %9u",&a,&b,&c,&d,&e,&f)==6) {
        category=3;
        snprintf(value,sizeof(value),"video-out targets=%u width=%u height=%u pitch=%u format=%#x tiling=%u",a,b,c,d,e,f);
    } else if (sscanf(line,"VideoOut flip %19llu: slot %9d arg=%18lld",&count,&slot,&arg)==3 && count<=3) {
        category=4;
        snprintf(value,sizeof(value),"video-out-first-flip count=%llu slot=%d",count,slot);
    } else if (sscanf(line,"Runtime: guest requested exit(%9d)",&status)==1 ||
               sscanf(line,"Runtime: guest requested _exit(%9d)",&status)==1) {
        category=5;
        snprintf(value,sizeof(value),"guest-exit status=%d",status);
    } else if (sscanf(line,"STOP: guest raised debug exception code=0x%8x",&a)==1) {
        category=6;
        snprintf(value,sizeof(value),"guest-debug-exception code=%#x",a);
    } else if (sscanf(line,"Runtime: flexible map of %19llu bytes failed (0x%8x), in use=%19llu",&count,&a,&address)==3) {
        category=7;
        snprintf(value,sizeof(value),"guest-memory-map-failed bytes=%llu status=%#x used=%llu",count,a,address);
    } else if (sscanf(line,"GNM invalid command array count=%9u",&a)==1) {
        category=8;
        snprintf(value,sizeof(value),"gnm-invalid-command-count count=%u",a);
    } else if (sscanf(line,"GNM rejected buffer %9u/%9u addr=0x%16llx bytes=%9u",&a,&b,&address,&c)==4) {
        category=9;
        snprintf(value,sizeof(value),"gnm-rejected-buffer index=%u of=%u bytes=%u",a,b,c);
    } else if (!strncmp(line,unsupported,strlen(unsupported)) && index && sscanf(index,"(index %9u)",&a)==1) {
        category=10;
        snprintf(value,sizeof(value),"guest-unresolved-import slot=%u",a);
    } else if (sscanf(line,"Starting linked module %19llu at image offset 0x%16llx; native bindings=%19llu",
                      &count,&address,&bindings)==3) {
        category=11;
        snprintf(value,sizeof(value),"guest-module-start module=%llu nativeBindings=%llu",count,bindings);
    } else {
        // Arbitrary guest printf, file/URL paths, error objects and detailed
        // debug/per-frame output must never become persisted user logs.
        return;
    }
    unsigned cap=(category==3 || category==4) ? 4 : 16;
    if (categoryCounts[category]>=cap) return;
    ++categoryCounts[category];
    snprintf(message,sizeof(message),"%s %s",s->name,value);
    writeMessage(message);
}

static int route(void *cookie,const char *data,int count) {
    G3MobileStream *s=cookie;
    pthread_mutex_lock(&lock);
    for (int i=0;i<count;++i) {
        unsigned char c=(unsigned char)data[i];
        if (c=='\n') {
            emitCaptured(s);
            s->used=0;
            s->overflow=false;
        } else if (c<32 || c>=127 || s->used==sizeof(s->partial)-1) {
            // Reject, not truncate, to avoid accepting a spoofed prefix.
            s->overflow=true;
        } else if (!s->overflow) s->partial[s->used++]=(char)c;
    }
    pthread_mutex_unlock(&lock);
    return count;
}

bool g3_mobile_log_capture_stdio(void) {
    if (captured_stdout && captured_stderr) return true;
    if (logfd<0) return false;
    FILE *out=funopen(&output,NULL,route,NULL,NULL);
    FILE *err=funopen(&errors,NULL,route,NULL,NULL);
    if (!out || !err) { if (out) fclose(out); if (err) fclose(err); return false; }
    if (setvbuf(out,NULL,_IOLBF,0) || setvbuf(err,NULL,_IOLBF,0)) {
        fclose(out); fclose(err); return false;
    }
    (void)fflush(stdout);
    (void)fflush(stderr);
    stdout=captured_stdout=out;
    stderr=captured_stderr=err;
    return true;
}

void g3_mobile_log_flush(void) {
    if (captured_stdout) (void)fflush(captured_stdout);
    if (captured_stderr) (void)fflush(captured_stderr);
    pthread_mutex_lock(&lock);
    emitCaptured(&output);
    emitCaptured(&errors);
    output.used=errors.used=0;
    output.overflow=errors.overflow=false;
    pthread_mutex_unlock(&lock);
}
#endif

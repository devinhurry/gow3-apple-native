// SPDX-License-Identifier: GPL-2.0-or-later
/* Included by runtime_file.c. The read-only mount and its index stay alive for
 * the whole guest session. Save files use ordinary sandbox descriptors. */
#include "Blocks.h"
#include "FirstBattleReplay.h"
static romfs_img *rom;
static G3Blocks *romBlocks;

int runtime_file_attach_romfs(const char *path) {
    if (rom) return -EBUSY;
    romfs_img *image=romfs_image_open_file(path);
    if (!image) return -errno;
    int64_t root=romfs_image_find(image,"romfs");
    if (root<0 || image->e[root].type || image->damaged) {
        romfs_image_close(image);
        return -EINVAL;
    }
    int status=G3BlocksOpen(image,&romBlocks);
    if (status) {
        romfs_image_close(image);
        return status;
    }
    image->root=(uint64_t)root;
    rom=image;
    return 0;
}
static const img_ent *image_lookup(const char *guest) {
    if (*guest=='/') guest+=!strncmp(guest,"/app0",5) ? 5 : 8;
    int64_t k=romfs_image_find(rom,guest);
    return k<0 ? NULL : rom->e+k;
}
static int image_stat(const img_ent *entry,GuestStat *out) {
    if (!out) return -EFAULT;
    if (!entry) return -ENOENT;
    *out=(GuestStat){.ino=(uint32_t)(entry-rom->e+1),.mode=entry->type ? 0100444 : 0040555,
                     .nlink=1,.size=entry->type ? (int64_t)G3BlocksSize(romBlocks,entry) : 0,.blksize=4096};
    out->blocks=((uint64_t)out->size+511)/512;
    return 0;
}
static Listing *image_list(const img_ent *dir) {
    Listing *l=calloc(1,sizeof(*l));
    if (!l || !dir->b) return l;
    size_t bytes=0;
    for (uint64_t i=0;i<dir->b;++i) bytes+=rom->e[dir->a+i].nlen+1;
    l->names=malloc(bytes);
    l->types=malloc(dir->b);
    l->offsets=calloc(dir->b,sizeof(size_t));
    if (!l->names || !l->types || !l->offsets) { free_listing(l); return NULL; }
    size_t off=0;
    for (uint64_t i=0;i<dir->b;++i) {
        const img_ent *e=rom->e+dir->a+i;
        l->types[i]=e->type ? 8 : 4;
        l->offsets[i]=off;
        memcpy(l->names+off,rom->names+e->name,e->nlen);
        off+=e->nlen;
        l->names[off++]=0;
    }
    l->count=dir->b;
    return l;
}
#ifdef G3_SHADOW_METADATA_SCOUT
#include "OpeningIOAudit.h"
#include "OpeningLifetimeAudit.h"
#include <time.h>
static unsigned openingOpenRows[9], openingReadRows[9], openingErrorRows[9];
static pthread_once_t openingLifetimeOnce=PTHREAD_ONCE_INIT;
static pthread_mutex_t openingLifetimeLock=PTHREAD_MUTEX_INITIALIZER;
static G3OpeningLifetime openingLifetime;
static uint64_t openingLifetimeSeq;
static bool openingLifetimeEnabled;
static void opening_lifetime_configure(void) {
    const char *scout=getenv("G3_SHADOW_FEET_CENSUS"), *audit=getenv("G3_SHADOW_OPENING_LIFETIME");
    openingLifetimeEnabled=scout && audit && !strcmp(scout,"1") && !strcmp(audit,"1");
}
/* Serialize only lifetime metadata, never any file/codec operations.
 * Event 5 is intentionally not produced: current Air logs have no genuine
 * uniquely attributable post-credits menu activation event. */
static uint64_t opening_lifetime(G3OpeningEvent event,uint64_t ticket,bool fresh) {
    pthread_once(&openingLifetimeOnce,opening_lifetime_configure);
    if(!openingLifetimeEnabled) return 0;
    pthread_mutex_lock(&openingLifetimeLock);
    const uint64_t seq=++openingLifetimeSeq;
    if(fresh) ticket=seq;
    const G3OpeningQualification q=g3_opening_observe(&openingLifetime,event,seq,ticket);
    if(seq<=25)
        fprintf(stderr,"opening-lifetime event=%u seq=%llu ticket=%llu state=%u "
                "menu_witness_bound=0 truncated=%u\n",(unsigned)event,(unsigned long long)seq,
                (unsigned long long)ticket,(unsigned)q,seq==25);
    pthread_mutex_unlock(&openingLifetimeLock);
    return ticket;
}
uint64_t g3OpeningLifetimeNew(G3OpeningEvent event) { return opening_lifetime(event,0,true); }
void g3OpeningLifetimeNote(G3OpeningEvent event,uint64_t ticket) {
    if(ticket && event!=G3OpeningMenuActivated) (void)opening_lifetime(event,ticket,false);
}

static unsigned opening_audit_member(const char *path) {
    const char *gate=getenv("G3_SHADOW_FEET_CENSUS");
    return gate && !strcmp(gate,"1") ? g3OpeningIOMember(path) : 0;
}
/* Summarize bounded calls only; keep one independent non-EOF error budget. */
static void opening_audit(unsigned member,const char *op,unsigned *counts,
                          int fd,int64_t offset,uint64_t wanted,int64_t result) {
    unsigned row=__atomic_fetch_add(&counts[member],1,__ATOMIC_RELAXED);
    if (row>8) return;
    fprintf(stderr,"opening-io mono_ns=%llu member=%u op=%s fd=%d off=%lld wanted=%llu rc=%lld truncated=%u\n",
            (unsigned long long)clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW),member,op,fd,(long long)offset,(unsigned long long)wanted,(long long)result,row==8);
}
#endif
static int image_open_inner(const char *guest,int flags) {
    const img_ent *e=image_lookup(guest);
    if (!e) return -ENOENT;
    if ((flags&0x20000) && e->type) return -ENOTDIR;
    Listing *dir=e->type ? NULL : image_list(e);
    if (!e->type && !dir) return -ENOMEM;
    pthread_mutex_lock(&lock);
    int fd=3;
    while (fd<MAX_FILES && files[fd].used) ++fd;
    if (fd==MAX_FILES) { pthread_mutex_unlock(&lock); free_listing(dir); return -EMFILE; }
    files[fd]=(File){.used=1,.host=-1,.entry=e,.dir=dir};
#ifdef G3_SHADOW_METADATA_SCOUT
    files[fd].opening_member=opening_audit_member(guest);
    if(files[fd].opening_member==1)
        files[fd].opening_lifetime=g3OpeningLifetimeNew(G3OpeningFileOpen);
#endif
    ++opens;
    pthread_mutex_unlock(&lock);
#ifdef G3_IOS_FIRST_BATTLE
    if (e->type) g3FirstBattleDidOpenMovie(guest);
#endif
    return fd;
}
static int image_open(const char *guest,int flags) {
    int result=image_open_inner(guest,flags);
#ifdef G3_SHADOW_METADATA_SCOUT
    unsigned member=opening_audit_member(guest);
    if (member) opening_audit(member,"open",openingOpenRows,result>=0 ? result : -1,0,0,result);
#endif
    return result;
}
static int64_t image_read(int fd,void *buffer,uint64_t size,int64_t offset,int advance) {
#ifdef G3_SHADOW_METADATA_SCOUT
    uint64_t requested=size;
    unsigned member=0;
#endif
    pthread_mutex_lock(&lock);
    File *f=get(fd);
    int64_t n=-EBADF;
    if (f && f->entry) {
        const img_ent *e=f->entry;
        uint64_t length=G3BlocksSize(romBlocks,e);
        if (advance) offset=(int64_t)f->position;
#ifdef G3_SHADOW_METADATA_SCOUT
        member=f->opening_member;
#endif
        if (f->dir) n=-EISDIR;
        else if (offset<0) n=-EINVAL;
        else if (!size || (uint64_t)offset>=length) n=0;
        else if (!buffer) n=-EFAULT;
        else {
            if (size>length-offset) size=length-offset;
            if (size>INT_MAX) size=INT_MAX;
            touch_for_write(buffer,size);
            n=G3BlocksRead(rom,romBlocks,e,buffer,size,(uint64_t)offset);
            if (n>=0) {
#ifdef G3_SHADOW_METADATA_SCOUT
                if(n>0 && f->opening_lifetime && !f->opening_read_noted) {
                    f->opening_read_noted=true;
                    g3OpeningLifetimeNote(G3OpeningFileRead,f->opening_lifetime);
                }
#endif
                if (advance) f->position+=(size_t)n;
                __atomic_add_fetch(&reads,1,__ATOMIC_RELAXED);
                __atomic_add_fetch(&bytes_read,(uint64_t)n,__ATOMIC_RELAXED);
            }
        }
    }
    pthread_mutex_unlock(&lock);
#ifdef G3_SHADOW_METADATA_SCOUT
    if (member) opening_audit(member,n<0 ? "read-error" : advance ? "read" : "pread",
                             n<0 ? openingErrorRows : openingReadRows,fd,offset,requested,n);
#endif
    return n;
}
static int64_t image_seek(int fd,int64_t offset,int whence) {
    pthread_mutex_lock(&lock);
    File *f=get(fd);
    int64_t pos=-EBADF;
    if (f && f->entry) {
        int64_t base=whence==SEEK_CUR ? (int64_t)f->position :
                     whence==SEEK_END ? (int64_t)G3BlocksSize(romBlocks,f->entry) : 0;
        if (__builtin_add_overflow(base,offset,&pos) || pos<0) pos=-EINVAL;
        else f->position=(size_t)pos;
    }
    pthread_mutex_unlock(&lock);
    return pos;
}

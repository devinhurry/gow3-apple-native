// SPDX-License-Identifier: GPL-2.0-or-later
#include "RenderDiagnostic.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

// Capture the FIRST failure per stage for the current boot. Never expose register dumps.
static pthread_mutex_t shaderLock=PTHREAD_MUTEX_INITIALIZER;
static struct { bool set; unsigned long long program; const char *reason,*detail; } shaderStage[3];
static struct { bool set, fragment; unsigned long long vs,ps; unsigned variant,line,op,index; int expected,actual; } indexedFailure;
typedef struct {
    G3DepthAttachmentRejection reason;
    unsigned long long vs,ps;
    unsigned line;
    G3DepthAttachmentInfo info;
    unsigned colorSlot; // 1 or 2 for indexed color, 0 for depth
    G3ColorStatus colorStatus;
} G3AttachmentFailure;
static char dualFailure[160];
const char *g3_render_dual_failure(G3DualStage stage,unsigned width,unsigned height,unsigned pitch,
                                   unsigned samples,G3DepthOwnerState owner) {
    static const char *const stages[]={
        "finish","submit","begin","primary","format","pipeline","params","scene","second","alias",
        "source-owner","source-samples","source-view","source-resolve","source-layout","source-read",
        "source-detile","source-upload","extent","commands","fragment-upload","vertex-upload","encoder"
    };
    _Static_assert(sizeof(stages)/sizeof(*stages)==G3DualEncoder+1,"dual stage labels");
    const char *name=(unsigned)stage<=G3DualEncoder ? stages[stage] : "unclassified";
    pthread_mutex_lock(&shaderLock);
    if (!dualFailure[0])
        snprintf(dualFailure,sizeof(dualFailure),"\ndual-color: stage=%s draw=%ux%u pitch=%u sourceSamples=%u owner=%s",
                 name,width,height,pitch,samples,g3_depth_owner_reason(owner));
    pthread_mutex_unlock(&shaderLock);
    return name;
}
void g3_render_dual_report(char *out,unsigned capacity) {
    if (!out || !capacity) return;
    pthread_mutex_lock(&shaderLock);
    snprintf(out,capacity,"%s",dualFailure);
    pthread_mutex_unlock(&shaderLock);
}
static _Thread_local G3AttachmentFailure depthPending;
static _Thread_local uint64_t depthPendingJob,depthPendingBoot;
static _Atomic uint64_t depthBoot;
static struct {
    G3AttachmentFailure failure;
    uint64_t receipt,job;
    G3GnmStop packet;
} depthWinner;
static uint64_t depthReceiptSerial; // Do not reuse tokens across boot resets.
const char *g3_depth_attachment_reason(G3DepthAttachmentRejection reason) {
    static const char *const names[]={"ok","missing-depth","depth-format","depth-registration-invalid",
        "depth-too-small","color-depth-extent","color-depth-samples"};
    return (unsigned)reason<sizeof(names)/sizeof(names[0]) ? names[reason] : "unclassified";
}
const char *g3_depth_owner_reason(G3DepthOwnerState owner) {
    static const char *const names[]={"unchecked","valid","unregistered","invalidated",
        "write-pending","mapping-unavailable","remapped"};
    return (unsigned)owner<sizeof(names)/sizeof(names[0]) ? names[owner] : "unchecked";
}
const char *g3_depth_bases_text(G3DepthBaseRelation relation) {
    static const char *const names[]={"not-captured","same","different","read-unset","write-unset","both-unset"};
    return (unsigned)relation<sizeof(names)/sizeof(names[0]) ? names[relation] : "not-captured";
}
const char *g3_color_invalidation_reason(G3ColorInvalidation cause) {
    static const char *const names[]={"none","target-store","writeback","label","dma",
                                      "exposure","fragmented","owner-mismatch"};
    return (unsigned)cause<sizeof(names)/sizeof(names[0]) ? names[cause] : "unclassified";
}
// Use the same job and winning-packet receipt for either attachment.
void g3_render_color_attachment_failure(bool secondary,G3ColorStatus status,unsigned long long vs,
                                        unsigned long long ps,unsigned line,unsigned width,unsigned height,unsigned samples) {
    if (!depthPendingJob || depthPending.reason || depthPending.colorSlot) return;
    depthPending=(G3AttachmentFailure){.vs=vs,.ps=ps,.line=line,.colorSlot=secondary ? 2u : 1u,
        .colorStatus=status,.info={.drawWidth=width,.drawHeight=height,.color={.samples=samples}}};
}
void g3_render_depth_attachment_failure(G3DepthAttachmentRejection reason,unsigned long long vs,unsigned long long ps,
                                        unsigned line,const G3DepthAttachmentInfo *info) {
    if(!reason || !info) return;
    if(depthPendingJob && !depthPending.reason && !depthPending.colorSlot)
        depthPending=(G3AttachmentFailure){.reason=reason,.vs=vs,.ps=ps,.line=line,.info=*info};
}
void g3_render_depth_begin_job(uint64_t job) {
    depthPendingJob=job;
    depthPendingBoot=atomic_load_explicit(&depthBoot,memory_order_acquire);
    depthPending.reason=G3DepthAttachmentOK;
    depthPending.colorSlot=0;
}
uint64_t g3_render_depth_commit_stop(const char *reason,uint64_t job,const G3GnmStop *packet) {
    if(!reason || strcmp(reason,"Metal 4 indexed triangles") || !job || job!=depthPendingJob ||
       (!depthPending.reason && !depthPending.colorSlot) || !packet || packet->site!=G3_GNM_PACKET || !packet->hasPacket ||
       packet->opcode<0 || packet->depth>G3_GNM_MAX_IB_DEPTH) return 0;
    pthread_mutex_lock(&shaderLock);
    uint64_t receipt=0;
    if(depthPendingBoot==atomic_load_explicit(&depthBoot,memory_order_relaxed) && !depthWinner.receipt && depthReceiptSerial!=UINT64_MAX) {
        receipt=++depthReceiptSerial;
        depthWinner=(__typeof__(depthWinner)){depthPending,receipt,job,*packet};
    }
    pthread_mutex_unlock(&shaderLock);
    g3_render_depth_begin_job(0);
    return receipt;
}
void g3_render_indexed_resource_failure(bool fragment,unsigned long long vs,unsigned long long ps,
                                        unsigned variant,unsigned line,unsigned op,unsigned index,int expected,int actual) {
    pthread_mutex_lock(&shaderLock);
    if (!indexedFailure.set) {
        indexedFailure=(__typeof__(indexedFailure)){true,fragment,vs,ps,variant,line,op,index,expected,actual};
    }
    pthread_mutex_unlock(&shaderLock);
}
void g3_render_shader_reset(void) {
    pthread_mutex_lock(&shaderLock);
    dualFailure[0]=0;
    memset(shaderStage,0,sizeof(shaderStage)); memset(&indexedFailure,0,sizeof(indexedFailure)); memset(&depthWinner,0,sizeof(depthWinner)); atomic_fetch_add_explicit(&depthBoot,1,memory_order_release); pthread_mutex_unlock(&shaderLock);
}
void g3_render_shader_failure(bool fragment,unsigned long long program,const char *reason,const char *detail) {
    static const char *const reasons[]={"missing-program","missing-layout","layout-rejected","translation-failed","metal-compile-failed",NULL};
    static const char *const details[]={"malformed-layout","descriptor-unmapped","attribute-unmapped","no-layout-to-decode","vertex-input-incompatible","clip-conversion-missing","reflection-layout-rejected",NULL};
    const char *r="unclassified",*d=NULL;
    for(unsigned n=0;reasons[n];n++) if(reason && !strcmp(reason,reasons[n])) r=reasons[n];
    for(unsigned n=0;details[n];n++) if(detail && !strcmp(detail,details[n])) d=details[n];
    unsigned i=fragment?1:0; pthread_mutex_lock(&shaderLock);
    if (!shaderStage[i].set) { shaderStage[i].program=program; shaderStage[i].reason=r; shaderStage[i].detail=d; shaderStage[i].set=true; }
    pthread_mutex_unlock(&shaderLock);
}
static void compute_error(unsigned long long program,const char *reason) {
    pthread_mutex_lock(&shaderLock);
    if (!shaderStage[2].set) {
        shaderStage[2].program=program;
        shaderStage[2].reason=reason;
        shaderStage[2].set=true;
    }
    pthread_mutex_unlock(&shaderLock);
}
void g3_render_compute_failure(unsigned long long program,bool wrongStage) {
    compute_error(program,wrongStage ? "wrong-stage" : "missing-program");
}
void g3_render_compute_rejection(unsigned long long program,G3ComputeRejection reason) {
    static const char *const text[]={"incompatible-specialization","descriptor-rejected",
        "metal-library-rejected","pipeline-create","writeback-failed","dispatch-rejected"};
    compute_error(program,(unsigned)reason<sizeof(text)/sizeof(text[0]) ? text[reason] : "unclassified");
}
void g3_render_stop_report(char *out,unsigned capacity,uint64_t depthReceipt) {
    if (!out || !capacity) return;
    pthread_mutex_lock(&shaderLock); out[0]=0;
    if(depthReceipt && depthReceipt==depthWinner.receipt && depthWinner.failure.colorSlot) {
        const G3AttachmentFailure *f=&depthWinner.failure;
        snprintf(out,capacity,"\nindexed-color: target=%s owner=%s cause=%s draw=%ux%u samples=%u"
                 "\nvs=%016llx ps=%016llx location=Geometry.inc:%u",
                 f->colorSlot==1 ? "primary" : "secondary",g3_depth_owner_reason(f->colorStatus.owner),
                 g3_color_invalidation_reason(f->colorStatus.cause),f->info.drawWidth,f->info.drawHeight,
                 f->info.color.samples,f->vs,f->ps,f->line);
    } else if(depthReceipt && depthReceipt==depthWinner.receipt) {
        const G3AttachmentFailure depthFailure=depthWinner.failure;
        const G3DepthAttachmentInfo *r=&depthFailure.info;
        size_t k=strlen(out);
        const char *owner=g3_depth_owner_reason(r->owner);
        snprintf(out+k,capacity-k,
                 "\nindexed-depth: reason=%s draw=%ux%u depth=%ux%u/%ux format=%u color=%ux%u/%ux format=%u owner=%s"
                 "\nvs=%016llx ps=%016llx location=Geometry.inc:%u",
                 g3_depth_attachment_reason(depthFailure.reason),r->drawWidth,r->drawHeight,
                 r->depth.width,r->depth.height,r->depth.samples,r->depth.format,
                 r->color.width,r->color.height,r->color.samples,r->color.format,owner,
                 depthFailure.vs,depthFailure.ps,depthFailure.line);
        if(r->bases!=G3DepthBasesUncaptured) {
            k=strlen(out);
            snprintf(out+k,capacity-k,"\nz-bases=%s z=%s guest-depth=%ux read-object=%ux%u/%ux format=%u",
                     g3_depth_bases_text(r->bases),g3_depth_access_text(r->depthTests,r->depthWrites),r->guestDepthSamples,
                     r->readSide.width,r->readSide.height,r->readSide.samples,r->readSide.format);
        }
    }
    for(unsigned i=0;i<3;i++) if(shaderStage[i].set) {
        size_t k=strlen(out); const char *detail=shaderStage[i].detail;
        snprintf(out+k,capacity-k,"\n%s: %016llx (%s%s%s)",i==2?"compute":i==1?"fragment":"vertex",shaderStage[i].program,shaderStage[i].reason,detail?"; ":"",detail?detail:"");
    }
    if (indexedFailure.set) {
        const char *op=indexedFailure.op==1 ? "texture-type" : indexedFailure.op==2 ? "resource-binding" :
                         indexedFailure.op==3 ? "pipeline-create" : indexedFailure.op==4 ? "reflection-layout" : "binding-setup";
        size_t k=strlen(out);
        if (indexedFailure.op==3)
            snprintf(out+k,capacity-k,"\nindexed-pipeline: op=%s vertex_variant=%u fragment_variant=%u location=Geometry.inc:%u"
                     "\nvs=%016llx ps=%016llx",op,indexedFailure.variant&255,indexedFailure.variant>>8,
                     indexedFailure.line,indexedFailure.vs,indexedFailure.ps);
        else
            snprintf(out+k,capacity-k,"\nindexed-bind: variant=%u op=%s binding=%u expected=%d actual=%d location=Geometry.inc:%u"
                     "\nstage=%s vs=%016llx ps=%016llx",indexedFailure.variant,op,indexedFailure.index,
                     indexedFailure.expected,indexedFailure.actual,indexedFailure.line,
                     indexedFailure.fragment ? "fragment" : "vertex",indexedFailure.vs,indexedFailure.ps);
    }
    pthread_mutex_unlock(&shaderLock);
}

void g3_render_shader_report(char *out,unsigned capacity) { g3_render_stop_report(out,capacity,0); }

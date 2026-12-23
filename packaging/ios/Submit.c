// SPDX-License-Identifier: GPL-2.0-or-later
/* The initial graphics ring uses a subset of base-console type-3 PM4.
 * Read the physical backing, including for guest pages with GPU protection.
 * Never acknowledge a draw, wait or fence that hasn't actually completed. */
#include <dispatch/dispatch.h>
#include <stdatomic.h>
#include "Bootstrap.h"
#include "Texture.h"
#include "runtime.h"
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

typedef struct {
    uint32_t context[0x400], sh[0x400], uconfig[0x400];
    uint32_t instances;
} Registers;

static uint64_t program(const uint32_t *regs) {
    if (regs[1]>255) return 0;
    uintptr_t addr=((uintptr_t)regs[1]<<40)|((uintptr_t)regs[0]<<8);
    uint32_t head[2];
    runtime_memory_read_backing(addr,head,sizeof(head));
    if (head[0]!=0xbeeb03ff || head[1]>=8192) return 0;
    uint8_t footer[24];
    runtime_memory_read_backing(addr+(head[1]+1)*8,footer,sizeof(footer));
    if (memcmp(footer,"OrbShdr",7) || footer[7]!=7) return 0;
    uint64_t hash;
    memcpy(&hash,footer+16,sizeof(hash));
    return hash;
}

static uintptr_t pointer(const uint32_t *p) {
    return p[0]|((uintptr_t)p[1]<<32);
}

static int read_buffer(const uint32_t *desc,unsigned stride,unsigned count,void *dst) {
    uintptr_t addr=desc[0]|((uintptr_t)(desc[1]&0xfff)<<32);
    if ((desc[1]>>16)!=stride || desc[2]!=count || !runtime_memory_is_mapped(addr,stride*count)) return 0;
    runtime_memory_read_backing(addr,dst,stride*count);
    return 1;
}

static const char *draw(const Registers *r,uint32_t vertices) {
    const uint32_t *c=r->context, *s=r->sh;
    G3Draw d={.vs=program(s+0x48),.ps=program(s+8),.address=(uintptr_t)c[0x318]<<8,
              .width=c[0xd]&0x7fff,.height=(c[0xd]>>16)&0x7fff};
    // Some reset packets omit the scissor. The color target descriptor
    // carries the display dimensions in the GNM extent hint.
    if (!c[0xd] && !c[0xc]) {
        d.width=c[0x31e]&0xffff;
        d.height=c[0x31e]>>16;
    }
    if (vertices!=3 || r->instances!=1) return "GNM primitive count";
    if (!c[0x8e] && !s[8] && r->uconfig[0x242]==0x11 && (c[0]&3)==3 &&
        (c[0x10]&3)==3 && (c[0x11]&1) && c[0x14] && c[0x15] && !c[0xc]) {
        d.address=(uintptr_t)c[0x14]<<8;
        d.stencil_address=(uintptr_t)c[0x15]<<8;
        d.depth_samples=1u<<((c[0x10]>>2)&3);
        d.stencil=c[0xa]&255;
        memcpy(&d.depth,c+0xb,sizeof(float));
        return gow3_ios_draw(&d) ? NULL : "Metal 4 depth and stencil";
    }
    d.format=c[0x31c];
    d.color_samples=1u<<((c[0x31d]>>12)&7);
    if (c[0x8e]&0xfffffff0u) {
        // The first two-output pass reads a two-sample tiled color image.
        // A spatially uniform input has an exact linear representation,
        // independent of tile order and sample selection. Check every word.
        if (r->uconfig[0x242]!=4 || c[0x8e]!=255 || c[0x8f]!=255 || c[0x1e0] ||
            c[0x200]!=0x700730 || c[0x31c]!=0x28e28 || c[0x32b]!=0x28e28 ||
            c[0x32d]!=c[0xd] || c[0xc] || !d.width || !d.height || d.width>4096 || d.height>4096 ||
            d.color_samples!=1 || !d.vs || !d.ps) return "GNM multiple render targets";
        d.second=(uintptr_t)c[0x327]<<8;
        const uint32_t *t=s+0x10;
        d.color_source=(pointer(t)&0x3fffffffffULL)<<8;
        if ((t[1]>>20)!=0x24a || t[3]!=0xe4e10f2e || (t[2]&0x3fff)+1!=d.width ||
            ((t[2]>>14)&0x3fff)+1!=d.height || ((t[4]>>13)&0x3fff)+1!=d.width ||
            !runtime_memory_is_mapped(d.second,d.width*d.height*4ull)) return "GNM dual color descriptors";
        uint32_t vb[4];
        runtime_memory_read_backing(pointer(s+0x4e),vb,sizeof(vb));
        if (!read_buffer(vb,20,3,d.vertices) || !read_buffer(s+0x18,16,2,d.fragment_params) ||
            !read_buffer(s+0x54,16,1,d.vertex_params)) return "GNM dual color buffers";
        size_t bytes=d.width*((d.height+63u)&~63u)*8ull;
        if (!runtime_memory_is_mapped(d.color_source,bytes)) return "GNM dual color source";
        uint8_t *data=malloc(bytes);
        if (!data) return "GNM color allocation";
        runtime_memory_read_backing(d.color_source,data,bytes);
        if (memcmp(data,data+4,bytes-4)) { free(data); return "GNM tiled MSAA color input"; }
        d.uniform_image=data;
        int ok=gow3_ios_draw(&d);
        free(data);
        return ok ? NULL : "Metal 4 dual color pass";
    }
    if (d.format==0x61714) return "GNM RG16F reduction";
    if (c[0xc] || c[0x8e]!=15 || c[0x8f]!=15 ||
        (d.format!=0x28828 && d.format!=0x28e28 && d.format!=0x60710) ||
        !d.width || !d.height || !d.vs || !d.ps) return "GNM render state";
    if (r->uconfig[0x242]==0x11) {
        if (c[0x1e0]&0x40000000 || !read_buffer(s+0x10,16,1,d.color)) return "GNM PS bindings";
        return gow3_ios_draw(&d) ? NULL : "Metal 4 rectangle";
    }
    if (r->uconfig[0x242]!=4) return "GNM triangle topology";
    uint32_t desc[4];
    runtime_memory_read_backing(pointer(s+0x4e),desc,sizeof(desc));
    if (!read_buffer(desc,8,3,d.vertices)) return "GNM vertex buffer";
    const uint32_t *t=s+0x10;
    if (d.format==0x60710 && !c[0x1e0] && c[0x200]==0x700776 && t[3]==0xe4110204) {
        if (!read_buffer(s+0x18,16,1,d.depth_params)) return "GNM depth constants";
        d.input_z=(pointer(t)&0x3fffffffffULL)<<8;
        d.output_z=(uintptr_t)c[0x14]<<8;
        d.stencil_address=(uintptr_t)c[0x15]<<8;
        d.tex_width=1+(t[2]&0x3fff);
        d.tex_height=1+((t[2]>>14)&0x3fff);
        if (!d.input_z || !d.output_z || !runtime_memory_is_mapped(d.output_z,d.width*d.height*4ull))
            return "GNM depth target";
        return gow3_ios_draw(&d) ? NULL : "Metal 4 depth downsample";
    }
    if (!c[0x1e0] && c[0x200]==0x7007f7 && c[0x10b]==0x333333 && t[3]==0xe4110204) {
        uint32_t table[16];
        runtime_memory_read_backing(pointer(s+0xe),table,sizeof(table));
        if (table[3]!=0xe4110924 || t[2]!=table[2] || (t[1]>>20)!=0x1c4 ||
            (table[1]>>20)!=1 || !read_buffer(table+12,16,9,d.depth_params)) return "GNM depth descriptors";
        d.input_z=(pointer(t)&0x3fffffffffULL)<<8;
        d.input_stencil=(pointer(table)&0x3fffffffffULL)<<8;
        d.output_z=(uintptr_t)c[0x14]<<8;
        d.stencil_address=(uintptr_t)c[0x15]<<8;
        d.tex_width=1+(t[2]&0x3fff);
        d.tex_height=1+((t[2]>>14)&0x3fff);
        d.stencil=c[0x10c]&255;
        if (!d.input_z || !d.input_stencil || !d.output_z || !d.stencil_address ||
            !runtime_memory_is_mapped(d.output_z,d.width*d.height*4ull)) return "GNM depth target";
        return gow3_ios_draw(&d) ? NULL : "Metal 4 depth prepass";
    }
    // The opening's three color passes use the previous MRT output, then a
    // depth mask, then alpha-blend the result over the original scene.
    if (d.format==0x28e28 && c[0x200]==0x700730 &&
        (c[0x1e0]==0x20410101 || c[0x1e0]==0x60410504) &&
        (t[1]>>20)==10 && (t[3]==0x94a00f2e || t[3]==0x94e00f2e) &&
        t[8]==0x100012 && t[10]==0x2500000 && d.color_samples==1) {
        d.color_source=(pointer(t)&0x3fffffffffULL)<<8;
        d.tex_width=1+(t[2]&0x3fff);
        d.tex_height=1+((t[2]>>14)&0x3fff);
        d.post_blend=c[0x1e0]>>30;
        if (!d.color_source || d.address==d.color_source ||
            (d.vs!=0xabd418f256453c3eULL && d.vs!=0x107d87f956453c3eULL))
            return "GNM post-processing source";
        uint32_t bindings[16];
        if (!runtime_memory_is_mapped(pointer(s+0xe),sizeof(bindings))) return "GNM post-processing table";
        runtime_memory_read_backing(pointer(s+0xe),bindings,sizeof(bindings));
        if (d.ps==0xabd418f2b4587d5dULL && d.vs==0xabd418f256453c3eULL) {
            d.post_inputs=1;
            if (!read_buffer(bindings,16,1,d.fragment_params)) return "GNM color parameters";
        } else if (d.ps==0x107d87f9d56574cfULL && d.vs==0x107d87f956453c3eULL && !d.post_blend) {
            d.post_inputs=2;
            if (((pointer(bindings)&0x3fffffffffULL)<<8)!=d.address || (bindings[1]>>20)!=10 ||
                bindings[2]!=t[2] || bindings[3]!=0x94e00f2e || bindings[8]!=0x12 || bindings[10]!=0x1000000 ||
                !read_buffer(bindings+12,16,2,d.fragment_params)) return "GNM color mask";
        } else return "GNM post-processing program";
        return gow3_ios_draw(&d) ? NULL : "Metal 4 post-processing";
    }
    if (c[0x1e0]!=0x40000504) return "GNM post-processing";
    runtime_memory_read_backing(pointer(s+0xe),desc,sizeof(desc));
    if (!read_buffer(desc,16,1,d.color)) return "GNM fragment buffer";
    d.tex_width=1+(t[2]&0x3fff);
    d.tex_height=1+((t[2]>>14)&0x3fff);
    d.tex_pitch=1+((t[4]>>13)&0x3fff);
    d.tex_format=t[1]>>20;
    int bc1=d.tex_format==35 && t[3]==0x90d003ac;
    int bc4=d.tex_format==38 && t[3]==0x90d00324;
    if ((!bc1 && !bc4) || d.tex_width>d.tex_pitch ||
        d.tex_pitch>4096 || d.tex_height>4096) return "GNM texture format";
    uintptr_t address=(pointer(t)&0x3fffffffffULL)<<8;
    size_t bytes=g3_bc_size(d.tex_pitch,d.tex_height);
    if (!runtime_memory_is_mapped(address,bytes)) return "GNM texture address";
    uint8_t *copy=malloc(bytes);
    if (!copy) return "GNM texture allocation";
    runtime_memory_read_backing(address,copy,bytes);
    d.texture=copy;
    int ok=gow3_ios_draw(&d);
    free(copy);
    return ok ? NULL : "Metal 4 textured triangle";
}

static int wait_memory(const uint32_t *p) {
    uintptr_t addr=p[1]|((uintptr_t)p[2]<<32);
    if (p[0]!=0x14 || !runtime_memory_is_mapped(addr,4)) return 0;
    for (unsigned i=0;i<4500;i++) {
        uint32_t value;
        runtime_memory_read_backing(addr,&value,4);
        if ((value&p[4])!=p[3]) return 1;
        usleep(1000);
    }
    return 0;
}

extern uint64_t runtime_read_tsc(void), runtime_tsc_frequency(void);

static int finish_event(const uint32_t *p) {
    uintptr_t addr=p[1]|((uintptr_t)(p[2]&0xffff)<<32);
    unsigned irq=(p[2]>>24)&3, source=p[2]>>29;
    uint64_t value=p[3]|((uint64_t)p[4]<<32);
    if (irq==3 || (irq==1 && source!=0) || source>4) return 0;
    if (source==3) value=clock_gettime_nsec_np(CLOCK_MONOTONIC);
    if (source==4) value=(__uint128_t)runtime_read_tsc()*800000000/runtime_tsc_frequency();
    if (source && !runtime_memory_write_backing(addr,&value,source==1 ? 4 : 8)) return 0;
    if (irq) gow3_ios_eop();
    return 1;
}

static const char *execute(Registers *r,const uint32_t *words,uint32_t total) {
    for (uint32_t at=0;at<total;) {
        uint32_t header=words[at];
        if (header>>30==2) { ++at; continue; }
        uint32_t length=2+((header>>16)&0x3fff);
        if (header>>30!=3 || length>total-at) return "GNM malformed packet";
        unsigned op=(header>>8)&255;
        const uint32_t *p=words+at+1;
        switch (op) {
            case 0x10: case 0x28: case 0x2a: case 0x58: break; /* NOP, context, index type, acquire */
            case 0x12: memset(r,0,sizeof(*r)); r->instances=1; break;
            case 0x2f: r->instances=p[0]; break;
            case 0x69: case 0x76: case 0x79: {
                uint32_t *regs=op==0x69 ? r->context : op==0x76 ? r->sh : r->uconfig;
                if (p[0]>=0x400 || length<3 || length-2>0x400-p[0]) return "GNM register range";
                memcpy(regs+p[0],p+1,(length-2)*4);
                break;
            }
            case 0x2d: {
                if (length!=3 || p[1]!=2) return "GNM DRAW_INDEX_AUTO";
                const char *err=draw(r,p[0]);
                if (err) return err;
                break;
            }
            case 0x46: /* Cache flush. All preceding draws have completed on the GPU. */
                if (length!=2 || (p[0]!=0x716 && p[0]!=0x72a)) return "GNM EVENT_WRITE";
                break;
            case 0x3c:
                if (length!=7 || !wait_memory(p)) return "GNM WAIT_REG_MEM";
                break;
            case 0x47:
                if (length!=6 || !finish_event(p)) return "GNM EVENT_WRITE_EOP";
                break;
            default:
                fprintf(stderr,"GNM: unsupported opcode %#x at %u\n",op,at);
                return "GNM opcode";
        }
        at+=length;
    }
    return NULL;
}

/* Submit copies commands, then returns to the guest event loop. In
 * particular WAIT_REG_MEM can depend on the submitting CPU thread consuming
 * the preceding flip. A synchronous implementation deadlocks there. */
typedef struct {
    uint32_t total;
    uint32_t words[];
} Submission;

static dispatch_queue_t ring;
static pthread_once_t once=PTHREAD_ONCE_INIT;
static atomic_int failed;
static atomic_int boundary;
static void make_ring(void) {
    ring=dispatch_queue_create("org.gow3pc.ios.gnm",DISPATCH_QUEUE_SERIAL);
}

static void process(void *opaque) {
    Submission *job=opaque;
    if (!atomic_load(&failed)) {
        Registers registers={.instances=1};
        const char *err=execute(&registers,job->words,job->total);
        if (err) {
            atomic_store(&failed,1);
            fprintf(stderr,"GNM worker stopped: %s\n",err);
            gow3_ios_post_stop(err);
        }
    }
    free(job);
}

static void drained(void *unused) { (void)unused; }

int32_t g3_submit_done(void) {
    atomic_store(&boundary,1);
    return 0;
}

int32_t g3_submit(uint32_t count,const uint32_t **buffers,const uint32_t *sizes,
                  const uint32_t **constants,const uint32_t *constant_sizes) {
    if (!buffers || !sizes || !count || count>64) return (int32_t)0x80d11000;
    pthread_once(&once,make_ring);
    if (atomic_exchange(&boundary,0)) dispatch_sync_f(ring,NULL,drained);
    if (atomic_load(&failed)) return (int32_t)0x80d11000;
    uint32_t bytes=0;
    for (uint32_t i=0;i<count;i++) {
        if (!buffers[i] || !sizes[i] || sizes[i]%4 || sizes[i]>0x3ffffc ||
            (uintptr_t)buffers[i]>UINTPTR_MAX-sizes[i] ||
            !runtime_memory_is_mapped((uintptr_t)buffers[i],sizes[i])) return (int32_t)0x80d11000;
        if (constants && constant_sizes && constant_sizes[i]) gow3_ios_missing("GNM constant commands");
        bytes+=sizes[i];
    }
    Submission *job=malloc(sizeof(*job)+bytes);
    if (!job) gow3_ios_stop("GNM memory allocation");
    job->total=0;
    for (uint32_t i=0;i<count;i++) {
        runtime_memory_read_backing((uintptr_t)buffers[i],job->words+job->total,sizes[i]);
        job->total+=sizes[i]/4;
    }
    dispatch_async_f(ring,job,process);
    return 0;
}

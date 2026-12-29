// SPDX-License-Identifier: GPL-2.0-or-later
#if defined(G3_HOST_EOP_PROBE)
FILE *g3GraphFile;
static NSMapTable *g3GraphBuffers;
static unsigned g3GraphSerial;

// Give visibility buffers trace-local names without retaining them or logging addresses.
unsigned g3GraphBuffer(id<MTLBuffer> buffer) {
    NSNumber *number=[g3GraphBuffers objectForKey:buffer];
    if (!number) {
        number=@(++g3GraphSerial);
        [g3GraphBuffers setObject:number forKey:buffer];
    }
    return number.unsignedIntValue;
}

// Use the same ingress anchor as fixed replay. Set the finite profiler
// range before any encoder in the selected jobs can acquire a heap.
void g3GraphProbeBegin(uint64_t job,uint64_t bytes) {
    static bool armed;
    if (armed || !g3ProfileDevice || job<1900 || bytes<1000000) return;
    const char *mode=getenv("G3_FRAME_GRAPH");
    if (!mode || strcmp(mode,"battle")) return;
    if (atomic_load(&g_cur_frame)!=job || g_gp_every || g_gp_f0!=0 || g_gp_f1!=0 ||
        job>INT64_MAX-680 || !g3EopTraceEnabled) {
        fprintf(stderr,"battle graph cannot arm job=%llu profile=%llu\n",job,atomic_load(&g_cur_frame));
        abort();
    }
    armed=true;
    g_gp_f0=(long)job+675;
    g_gp_f1=g_gp_f0+5;
    fprintf(stderr,"battle graph anchor=%llu first=%ld last=%ld\n",job,g_gp_f0,g_gp_f1);
}

// Use the profiler's finite range only. Never start halfway through a job.
static void g3GraphBoundary(uint64_t next) {
    if (g3GraphFile) {
        fprintf(g3GraphFile,"seal %llu\n",(unsigned long long)g3WorkerIngressJob());
        if (ferror(g3GraphFile) || fflush(g3GraphFile)) abort();
        if (next>(uint64_t)g_gp_f1) {
            if (fclose(g3GraphFile)) abort();
            g3GraphFile=NULL;
            g3GraphBuffers=nil;
        }
    }
    if (next==(uint64_t)g_gp_f0 && getenv("G3_FRAME_GRAPH")) {
        if (g_gp_every || g_gp_f1<g_gp_f0 || g_gp_f1-g_gp_f0>7 || !g3EopTraceEnabled) abort();
        g3GraphBuffers=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsWeakMemory|NSPointerFunctionsObjectPointerPersonality
                                             valueOptions:NSPointerFunctionsStrongMemory];
        g3GraphFile=fopen("frame-graph.trace","wx");
        if (!g3GraphFile) { perror("frame-graph.trace"); abort(); }
    }
    if (g3GraphFile) fprintf(g3GraphFile,"job %llu\n",(unsigned long long)next);
}

void g3GraphImage(const char *role,unsigned slot,id<MTLTexture> view) {
    if (!view) return;
    id<MTLTexture> root=view;
    NSUInteger m=0,s=0;
    while (root.parentTexture) {
        m+=root.parentRelativeLevel;
        s+=root.parentRelativeSlice;
        root=root.parentTexture;
    }
    fprintf(g3GraphFile,"image %s %u %llx %llx %lu %lu %lu %lu %lu %lu %lu %lu\n",
            role,slot,(unsigned long long)root.gpuResourceID._impl,(unsigned long long)view.gpuResourceID._impl,
            m,s,view.width,view.height,view.depth,view.sampleCount,(NSUInteger)view.pixelFormat,view.mipmapLevelCount);
}

static void g3GraphAttachment(const char *role,unsigned slot,MTLRenderPassAttachmentDescriptor *a) {
    if (!a.texture) return;
    g3GraphImage(role,slot,a.texture);
    fprintf(g3GraphFile,"actions %lu %lu %lu %lu\n",a.level,a.slice,(NSUInteger)a.loadAction,(NSUInteger)a.storeAction);
    g3GraphImage("resolve",slot,a.resolveTexture);
}

static void g3GraphStart(char kind,MTL4RenderPassDescriptor *desc) {
    fprintf(g3GraphFile,"begin %d %c %u\n",g_gp_cur,kind,g_seg);
    if (kind!='R') return;
    for (unsigned i=0;i<8;i++) g3GraphAttachment("color",i,desc.colorAttachments[i]);
    g3GraphAttachment("depth",0,desc.depthAttachment);
    g3GraphAttachment("stencil",0,desc.stencilAttachment);
}
#endif

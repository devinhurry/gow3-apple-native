// SPDX-License-Identifier: GPL-2.0-or-later
// Four complete renderings per round with live, unpinned scene color.
// After warm-up, each four rounds balance position and ordered neighbors.
// A diagnosis never relaxes a comparison in the other fixed controls.
// A two-sample comparison must observe the actual stored resolve input.
// Require it to survive the rest of the job, including any view aliases.
static void fixedAlphaPrepare(G3FixedFrame *f,id<MTLTexture> scene) {
    if (!f->alphaMS) return;
    const rec_t *calls=f->calls.bytes;
    FIXED_REQUIRE(f->lastSceneWrite && f->lastSceneWrite<=f->calls.length/sizeof(rec_t));
    rec_t call=calls[f->lastSceneWrite-1];
    FIXED_REQUIRE(call.op==RO_RE_BEGIN);
    MTL4RenderPassDescriptor *pass=rec_id(call.a[0]);
    MTLRenderPassColorAttachmentDescriptor *color=pass.colorAttachments[0];
    id<MTLTexture> t=color.texture,root=t.parentTexture ?: t;
    FIXED_REQUIRE(t.sampleCount==2 && t.textureType==MTLTextureType2DMultisample &&
                  t.pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB && (t.usage&MTLTextureUsageShaderRead) &&
                  t.width==1280 && t.height==720 && !t.parentRelativeLevel && !t.parentRelativeSlice &&
                  !root.parentTexture && !root.buffer && color.resolveTexture==scene &&
                  !color.level && !color.slice && !color.resolveLevel && !color.resolveSlice &&
                  color.storeAction==MTLStoreActionStoreAndMultisampleResolve &&
                  [[f->lastWrite objectForKey:root] unsignedIntegerValue]==f->lastSceneWrite);
    f->alphaSource=[t newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm];
    static id<MTLComputePipelineState> pipeline;
    static dispatch_once_t once;
    dispatch_once(&once,^{
        const char *path=getenv("G3_FIXED_ALPHA_LIBRARY");
        FIXED_REQUIRE(path && *path);
        NSURL *url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        id<MTLLibrary> library=[g_q4.device newLibraryWithURL:url error:NULL];
        id<MTL4Compiler> compiler=[g_q4.device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:NULL];
        FIXED_REQUIRE(compiler && library);
        MTL4LibraryFunctionDescriptor *fn=[MTL4LibraryFunctionDescriptor new];
        fn.library=library;
        fn.name=@"inspectAlpha";
        MTL4ComputePipelineDescriptor *desc=[MTL4ComputePipelineDescriptor new];
        desc.computeFunctionDescriptor=fn;
        pipeline=[compiler newComputePipelineStateWithDescriptor:desc compilerTaskOptions:nil error:NULL];
    });
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=1;
    layout.maxTextureBindCount=1;
    f->alphaTable=[g_q4.device newArgumentTableWithDescriptor:layout error:NULL];
    FIXED_REQUIRE(pipeline && f->alphaSource && f->alphaTable);
    f->alphaProbe=pipeline;
    [f->alphaTable setTexture:f->alphaSource.gpuResourceID atIndex:0];
}

static void fixedAlphaTrial(id<MTLResidencySet> set,id<MTLBuffer> reference,id<MTLBuffer> readback) {
    G3FixedFrame *f=fixedFrame;
    enum { pixels=1280*720 };
    const unsigned planes=f->alphaMS ? 4 : 2;
    FIXED_REQUIRE(f->scene && reference.length==(f->alphaMS ? 24u : 8u)*pixels && readback.length==reference.length);
    const char *arms="OGUH",*order[]={"OGHU","GUOH","UHGO","HOUG"};
    NSData *first[4]={nil,nil,nil,nil};
    __attribute__((objc_precise_lifetime)) NSMutableData *mask=[NSMutableData dataWithLength:planes*pixels];
    uint8_t *moving=mask.mutableBytes;
    FIXED_REQUIRE(moving);
    unsigned variants=0;
    for (unsigned round=0;round<1+2*f->groups;round++) {
        for (unsigned k=0;k<4;k++) @autoreleasepool {
            char arm=round ? order[(round-1)%4][k] : arms[k];
            unsigned index=(unsigned)(strchr(arms,arm)-arms);
            f->alphaArm=index;
            unsigned changed=0,binds=0,restored=0,split=0;
            double ms=fixedPlay(NO,YES,NO,set,&changed,&binds,&restored,&split,nil);
            if (!round && !k) variants=changed;
            FIXED_REQUIRE(binds==1 && changed==variants && !restored && !split);
            fixedCopy(nil,NO,readback);
            const uint32_t *now=readback.contents,*live=reference.contents;
            if (!round) first[index]=[NSData dataWithBytes:now length:planes*4*pixels];
            const uint32_t *base=first[index].bytes;
            unsigned scene=0,out=0,sceneLive=0,outLive=0;
            for (unsigned j=0;j<pixels;j++) {
                if (base[j+pixels]!=now[j+pixels]) { ++scene; moving[j+pixels]|=1u<<index; }
                if (base[j]!=now[j]) { ++out; moving[j]|=1u<<index; }
                sceneLive+=live[j+pixels]!=now[j+pixels];
                outLive+=live[j]!=now[j];
            }
            fprintf(stderr,"fixed alpha=%llu round=%u arm=%c variants=%u ms=%.6f scene=%u output=%u "
                    "sceneLive=%u outputLive=%u\n",f->job,round,arm,variants,ms,scene,out,sceneLive,outLive);
            if (f->alphaMS) {
                unsigned changedSample[2]={0},liveSample[2]={0};
                for (unsigned s=0;s<2;s++) for (unsigned j=(s+2)*pixels;j<(s+3)*pixels;j++) {
                    if (base[j]!=now[j]) { ++changedSample[s]; moving[j]|=1u<<index; }
                    liveSample[s]+=live[j]!=now[j];
                }
                fprintf(stderr,"fixed alphaMS=%llu round=%u arm=%c s0=%u s1=%u live0=%u live1=%u\n",
        f->job,round,arm,changedSample[0],changedSample[1],liveSample[0],liveSample[1]);
            }
        }
    }
    // Compare the first images separately from each arm's own repeatability.
    for (unsigned a=0;a<3;a++) for (unsigned b=a+1;b<4;b++) {
        const uint32_t *left=first[a].bytes,*right=first[b].bytes;
        G3FixedDiff scene=g3FixedDiff(left+pixels,right+pixels,pixels);
        G3FixedDiff output=g3FixedDiff(left,right,pixels);
        unsigned stable[2]={0},bits=(1u<<a)|(1u<<b);
        for (unsigned j=0;j<2*pixels;j++)
            stable[j>=pixels]+=left[j]!=right[j] && !(moving[j]&bits);
        fprintf(stderr,"fixed alphaPair=%llu pair=%c%c scene=%u scenePeak=%u output=%u outputPeak=%u "
                "stableScene=%u stableOutput=%u\n",f->job,arms[a],arms[b],scene.pixels,scene.peak,
                output.pixels,output.peak,stable[1],stable[0]);
        if (f->alphaMS) {
            unsigned diff[2]={0},kept[2]={0};
            for (unsigned s=0;s<2;s++) for (unsigned j=(s+2)*pixels;j<(s+3)*pixels;j++) {
                if (left[j]==right[j]) continue;
                diff[s]++;
                kept[s]+=!(moving[j]&bits);
            }
            fprintf(stderr,"fixed alphaMSPair=%llu pair=%c%c s0=%u s1=%u stable0=%u stable1=%u\n",
                    f->job,arms[a],arms[b],diff[0],diff[1],kept[0],kept[1]);
        }
    }
}

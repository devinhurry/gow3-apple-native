// SPDX-License-Identifier: GPL-2.0-or-later
// Three complete renderings per round with live, unpinned scene color.
// Rotate through all permutations so each arm can follow either other one.
// A diagnosis never relaxes a comparison in the other fixed controls.
static void fixedAlphaTrial(id<MTLResidencySet> set,id<MTLBuffer> reference,id<MTLBuffer> readback) {
    G3FixedFrame *f=fixedFrame;
    enum { pixels=1280*720 };
    FIXED_REQUIRE(f->scene && reference.length==8*pixels && readback.length==reference.length);
    const char *order[]={"OGU","UGO","GUO","OUG","UOG","GOU"};
    NSMutableData *first[3]={nil,nil,nil};
    unsigned variants=0;
    for (unsigned round=0;round<1+2*f->groups;round++) {
        for (unsigned k=0;k<3;k++) @autoreleasepool {
            char arm=order[round%6][k];
            unsigned index=arm=='O' ? 0 : arm=='G' ? 1 : 2;
            f->alphaArm=index;
            unsigned changed=0,binds=0,restored=0,split=0;
            double ms=fixedPlay(NO,YES,NO,set,&changed,&binds,&restored,&split,nil);
            if (!round && !k) variants=changed;
            FIXED_REQUIRE(binds==1 && changed==variants && !restored && !split);
            fixedCopy(nil,NO,readback);
            const uint32_t *now=readback.contents,*live=reference.contents;
            if (!round) first[index]=[NSMutableData dataWithBytes:now length:reference.length];
            const uint32_t *base=first[index].bytes;
            unsigned scene=0,out=0,sceneLive=0,outLive=0;
            for (unsigned j=0;j<pixels;j++) {
                scene+=base[j+pixels]!=now[j+pixels];
                out+=base[j]!=now[j];
                sceneLive+=live[j+pixels]!=now[j+pixels];
                outLive+=live[j]!=now[j];
            }
            fprintf(stderr,"fixed alpha=%llu round=%u arm=%c variants=%u ms=%.6f scene=%u output=%u "
                    "sceneLive=%u outputLive=%u\n",f->job,round,arm,variants,ms,scene,out,sceneLive,outLive);
        }
    }
    // Compare the first images separately from each arm's own repeatability.
    for (unsigned a=0;a<2;a++) for (unsigned b=a+1;b<3;b++) {
        const uint32_t *left=first[a].bytes,*right=first[b].bytes;
        G3FixedDiff scene=g3FixedDiff(left+pixels,right+pixels,pixels);
        G3FixedDiff output=g3FixedDiff(left,right,pixels);
        fprintf(stderr,"fixed alphaPair=%llu pair=%c%c scene=%u scenePeak=%u output=%u outputPeak=%u\n",
                f->job,"OGU"[a],"OGU"[b],scene.pixels,scene.peak,output.pixels,output.peak);
    }
}

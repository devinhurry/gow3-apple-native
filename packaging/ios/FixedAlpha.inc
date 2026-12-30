// SPDX-License-Identifier: GPL-2.0-or-later
// Four complete renderings per round with live, unpinned scene color.
// After warm-up, each four rounds balance position and ordered neighbors.
// A diagnosis never relaxes a comparison in the other fixed controls.
static void fixedAlphaTrial(id<MTLResidencySet> set,id<MTLBuffer> reference,id<MTLBuffer> readback) {
    G3FixedFrame *f=fixedFrame;
    enum { pixels=1280*720 };
    FIXED_REQUIRE(f->scene && reference.length==8*pixels && readback.length==reference.length);
    const char *arms="OGUH",*order[]={"OGHU","GUOH","UHGO","HOUG"};
    NSData *first[4]={nil,nil,nil,nil};
    __attribute__((objc_precise_lifetime)) NSMutableData *mask=[NSMutableData dataWithLength:2*pixels];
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
            if (!round) first[index]=[NSData dataWithBytes:now length:reference.length];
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
    }
}

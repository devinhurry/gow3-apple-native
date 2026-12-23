// SPDX-License-Identifier: GPL-2.0-or-later
// Run the mobile profile, image reader, controls and final Metal 4 pass on Mac.
// Input and snapshots stay local in the test working directory.
#import <AppKit/AppKit.h>
#import "Screen.h"
#import "Volumes.h"
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
extern void g3_set_pad(uint32_t, uint8_t, uint8_t, uint8_t, uint8_t);
static uint64_t gameFrames;
static BOOL benchmark;
static uint64_t changed,previousChanged,compareNS;
// A flip can reuse a previously drawn frame. In benchmark mode only,
// compare the complete scanout pixels after GPU completion. Keep two
// reusable buffers. No compression, screenshots or disk I/O in the window.
static void compareOutput(id<MTLTexture> image, int rendered) {
    static NSMutableData *prev, *next;
    NSUInteger w=image.width,h=image.height,bytes=w*h*4;
    uint64_t t=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if (next.length!=bytes) next=[NSMutableData dataWithLength:bytes];
    [image getBytes:next.mutableBytes bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    if (rendered && (!prev || prev.length!=bytes || memcmp(prev.bytes,next.bytes,bytes))) ++changed;
    NSMutableData *swap=prev; prev=next; next=swap;
    compareNS+=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)-t;
}

void g3_show_dialog(const char *title, const char *text, const char *const *items,
                    unsigned count, int focus) {
    fprintf(stderr,"System dialog needs interaction: %s (%u options)\n",title,count);
    gow3_ios_post_stop("Interactive system dialog");
}

static unsigned frames, stopAfter, lastVisible;
static _Atomic bool finished;
static unsigned interval = 60;
static uint64_t last;
static unsigned previous;
static uint64_t previousFlips;
static void snapshot(id<MTLTexture> image) {
    NSUInteger w = image.width, h = image.height;
    NSMutableData *pixels = [NSMutableData dataWithLength:w*h*4];
    [image getBytes:pixels.mutableBytes bytesPerRow:4*w fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    const uint8_t *src = pixels.bytes;
    NSBitmapImageRep *rgb = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
            pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:3 hasAlpha:NO isPlanar:NO
            colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:w*3 bitsPerPixel:24];
    uint8_t *dst = rgb.bitmapData;
    unsigned lo=255,hi=0;
    for (NSUInteger k=0;k<w*h;k++) {
        lo=MIN(lo,src[4*k+2]); hi=MAX(hi,src[4*k+2]);
        for (unsigned c=0;c<3;c++) dst[k*3+c]=src[k*4+2-c];
    }
    NSData *png = [rgb representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    NSString *path = [NSString stringWithFormat:@"frame-%06u.png",frames];
    if (!png || ![png writeToFile:path atomically:YES]) gow3_ios_post_stop("GPU snapshot write failed");
    if (hi-lo>32) lastVisible=frames;
    printf("Metal 4 output %u %lux%lu red=%u..%u\n",frames,w,h,lo,hi);
}

void g3_host_frame(id<MTLTexture> image,int rendered) {
    if (rendered) ++gameFrames;
    ++frames;
    static unsigned duration;
    FILE *f = fopen("pad.txt","r");
    if (f) {
        unsigned buttons=0, lx=128, ly=128, rx=128, ry=128, hold=1;
        int fields = fscanf(f,"%x %u %u %u %u %u",&buttons,&hold,&lx,&ly,&rx,&ry);
        fclose(f);
        unlink("pad.txt");
        if (fields>=1 && lx<256 && ly<256 && rx<256 && ry<256) {
            duration=MAX(1,hold);
            printf("Pad at frame %u: buttons=%x left=%u,%u hold=%u\n",frames,buttons,lx,ly,duration);
            g3_set_pad(buttons,lx,ly,rx,ry);
        }
    } else if (duration && !--duration) g3_set_pad(0,128,128,128,128);
    if (benchmark) compareOutput(image,rendered);
    uint64_t now=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if (!last || (benchmark ? frames%60==0 : now-last>=5000000000ull)) {
        uint64_t flips = gameFrames;
        if (last) printf("Host frame %u: rendered %.2f FPS, Metal output %.2f/s, generated 0\n",
                         frames,(flips-previousFlips)*1e9/(now-last),(frames-previous)*1e9/(now-last));
        if (last && benchmark)
            printf("Mac pixel check at %u: %llu different, %u outputs, %.3f FPS distinct, %.3f ms readback per output\n",
                frames,changed-previousChanged,frames-previous,(changed-previousChanged)*1e9/(now-last),
                compareNS/(1e6*(frames-previous)));
        previousChanged=changed;
        compareNS=0;
        last=now; previous=frames; previousFlips=flips;
    }
    if ((!benchmark && (frames==1 || frames==stopAfter || (interval && !(frames%interval)))) || !unlink("snapshot"))
        snapshot(image);
    if ((stopAfter && frames>=stopAfter) || !unlink("finish")) {
        finished=true;
        gow3_ios_post_stop("End of bounded run");
    }
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc!=6) return 2;
        setvbuf(stdout,NULL,_IOLBF,0);
        benchmark=getenv("G3_BENCH_NO_AUTO_CAPTURE")!=NULL;
        if (getenv("G3_HOST_FRAMES")) stopAfter=atoi(getenv("G3_HOST_FRAMES"));
        if (getenv("G3_CAPTURE_INTERVAL")) interval=atoi(getenv("G3_CAPTURE_INTERVAL"));
        NSDictionary *pins=[NSDictionary dictionaryWithContentsOfFile:@(argv[3])];
        NSString *problem=nil;
        NSDictionary *assets=G3ReadVolumes([NSURL fileURLWithPath:@(argv[1])],
            [NSURL fileURLWithPath:@(argv[2])],pins,&problem);
        if (!assets || ![pins[@"play"] boolValue]) { NSLog(@"Mount failed %@",problem); return 3; }
        G3Screen *screen=[G3Screen new];
        NSError *error=nil;
        if (![screen prepare:assets error:&error]) { NSLog(@"Metal 4: %@",error); return 4; }
        NSLog(@"Mobile pipeline ready on %@",screen.device.name);
        G3BootReport report={0};
        int code=gow3_ios_boot(argv[4],argv[1],argv[5],screen.display,&report);
        printf("Mobile result=%d modules=%llu functions=%llu flips=%llu pending=%s error=%s\n",
               code,report.modules,report.functions,report.flips,report.missing,report.error);
        printf("New game frames=%llu last non-flat sample=%u\n",gameFrames,lastVisible);
        int ok=finished && report.modules==2 && report.functions==[pins[@"functions"] unsignedLongLongValue] &&
               report.flips && !strcmp(report.missing,"End of bounded run") &&
               (frames<1000 || (gameFrames*10>=frames*9 && (benchmark ? changed>0 : lastVisible>=700)));
        fflush(NULL);
        _Exit(ok ? 0 : 5); // No teardown of live guest threads.
    }
}

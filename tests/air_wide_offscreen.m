// SPDX-License-Identifier: GPL-2.0-or-later
#import "Screen.h"
#import "Volumes.h"
#include "NativePlayDefaults.h"
#include <unistd.h>
#if !G3_AIR_WIDE_FIRST_RECT || G3_AIR_WIDE_WIDTH!=1560
#error This executable serves only the sealed Air 1560 probe
#endif
void g3_host_presented(double t) {(void)t;gow3_ios_stop("unexpected Air presentation");}
void g3_host_video_closed(void) {gow3_ios_stop("unexpected Air video close");}
void g3_host_frame(id<MTLTexture> image,int n) {(void)image;(void)n;gow3_ios_stop("unexpected Air produced frame");}
int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc!=6 || strcmp(getenv("G3_AIR_WIDE_REGISTRATION") ?: "","exclusive-registration-only") ||
            strcmp(getenv("G3_AIR_WIDE_FIRST_RECT") ?: "","1")) return 2;
        NSString *errorText=nil;
        NSDictionary *pins=[NSDictionary dictionaryWithContentsOfFile:@(argv[3])];
        NSURL *shared=[NSURL fileURLWithPath:@(argv[3])].URLByDeletingLastPathComponent;
        NSDictionary *assets=G3ReadVolumesWithBundle([NSURL fileURLWithPath:@(argv[1])],
            [NSURL fileURLWithPath:@(argv[2])],pins,shared,&errorText);
        G3Screen *screen=[G3Screen new];
        NSError *error=nil;
        if (!assets || ![pins[@"play"] boolValue] || !g3InstallNativePlayPassDefault() ||
            ![screen prepare:assets error:&error]) {
            NSLog(@"Air cold graphics rejected: %@ %@",errorText,error);
            return 4;
        }
        G3BootReport r={0};
        const int ok=gow3_ios_boot(argv[4],argv[1],argv[5],screen.airWideOffscreenDisplay,&r);
        fprintf(stderr,"air-wide-final draws=%llu flips=%llu targets=%d result=%s\n",
                (unsigned long long)r.draws,(unsigned long long)r.flips,r.buffers,r.error);
        fflush(NULL);
#if G3_AIR_WIDE_NEXT_BOUNDARY
        const char *expected="Air wide next typed boundary captured; no second dispatch";
#else
        const char *expected="Air wide one rectangle complete";
#endif
        _Exit(ok<0 && r.draws==1 && !r.flips && r.buffers==3 &&
              !strcmp(r.error,expected) ? 0:5);
    }
}

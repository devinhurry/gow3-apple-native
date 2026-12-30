// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdio.h>
#include <string.h>

typedef int Probe(int,char **);
extern Probe probe_planes,probe_direct_depth,probe_store_resolve,probe_grade,probe_exposure,probe_present_ring;

int main(int argc,char **argv) { @autoreleasepool {
    if (argc!=2 || strcmp(argv[1],"--run-metal4-probes")) return 2;
    NSString *root=NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent;
    NSString *library=[root stringByAppendingPathComponent:@"planes.metallib"];
    if (!library || ![NSFileManager.defaultManager fileExistsAtPath:library]) return 3;
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    if (![device supportsFamily:MTLGPUFamilyMetal4]) return 4;
    char *args[]={argv[0],(char *)library.fileSystemRepresentation,NULL};
    Probe *tests[]={probe_planes,probe_direct_depth,probe_store_resolve,probe_grade,probe_exposure,probe_present_ring};
    const unsigned count=sizeof(tests)/sizeof(*tests);
    setvbuf(stdout,NULL,_IONBF,0);
    printf("Metal 4 device=%s tests=%u\n",device.name.UTF8String,count);
    for (unsigned i=0;i<count;i++) {
        printf("Metal 4 probe=%u\n",i+1);
        if (tests[i](2,args)) return 5;
    }
    printf("Metal 4 probes passed=%u\n",count);
    return 0;
} }

// SPDX-License-Identifier: GPL-2.0-or-later
#if TARGET_OS_OSX && G3_SHADOW_METADATA_SCOUT && G3_AIR_GAIA_SHADOW_SAMPLE_BENCH
#include <simd/simd.h>
#include "GaiaShadowSample.h"

static BOOL g3GaiaBenchEnabled(void) {
    const char *mode=getenv("G3_GAIA_SHADOW_SAMPLE_BENCH");
    return mode && !strcmp(mode,"exact-loaded-gaia-eight-ground-points");
}
#define G3_GAIA_BENCH_POINTS "530:565,538:570,591:567,599:572,688:500,730:484,874:491,941:468"
static const simd_uint2 g3GaiaBenchPoints[]={{530,565},{538,570},{591,567},{599,572},{688,500},{730,484},{874,491},{941,468}};
static BOOL g3GaiaBenchArm(id<MTLDevice> device) {
    if(!getenv("G3_GAIA_SHADOW_SAMPLE_BENCH") && !getenv("G3_GAIA_SHADOW_SAMPLE_LIBRARY") &&
       !getenv("G3_GAIA_SHADOW_SAMPLE_POINTS")) return YES;
    const char *lib=getenv("G3_GAIA_SHADOW_SAMPLE_LIBRARY");
    const char *points=getenv("G3_GAIA_SHADOW_SAMPLE_POINTS");
    if(g3GaiaBenchEnabled() && lib && lib[0]=='/' && points && !strcmp(points,G3_GAIA_BENCH_POINTS)) {
        id<MTLLibrary> library=[device newLibraryWithURL:[NSURL fileURLWithPath:@(lib)] error:nil];
        if([library newFunctionWithName:@"gaia_shadow_color"] && [library newFunctionWithName:@"gaia_shadow_stencil"]) {
            fprintf(stderr,"gaia-shadow-bench armed=1 points=%s roi_verified=0\n",points);
            return YES;
        }
    }
    fprintf(stderr,"gaia-shadow-bench armed=0 reason=unqualified-mode-points-or-library\n");
    return NO;
}
static __weak id<MTLTexture> g3GaiaBenchSlot4,g3GaiaBenchDepth;
static G3ShadowStamp g3GaiaBenchSlot4Stamp;
static unsigned g3GaiaBenchSlot4Producer,g3GaiaBenchDepthFrame;
static unsigned g3GaiaBenchFront,g3GaiaBenchBack,g3GaiaBenchControl;
static BOOL g3GaiaBenchStencilChanged,g3GaiaBenchDone,g3GaiaBenchProduced;

- (BOOL)gaiaBenchRead:(id<MTLTexture>)ms resolved:(id<MTLTexture>)resolved stencilOwner:(id<MTLTexture>)depth
               frame:(unsigned)frame producer:(unsigned)producer resolveEvent:(unsigned)resolveEvent
                stamp:(G3ShadowStamp)stamp {
    if(!ms || !resolved || ms.width!=1280 || ms.height!=720 || resolved.width!=1280 || resolved.height!=720 ||
       ms.textureType!=MTLTextureType2DMultisample || resolved.textureType!=MTLTextureType2D ||
       ms.sampleCount!=2 || resolved.sampleCount!=1 || ms.pixelFormat!=MTLPixelFormatBGRA8Unorm ||
       resolved.pixelFormat!=MTLPixelFormatBGRA8Unorm || !producer || !resolveEvent || !stamp.mapping)
        return NO;
    const char *lib=getenv("G3_GAIA_SHADOW_SAMPLE_LIBRARY");
    if(!lib || lib[0]!='/') return NO;
    NSError *failure=nil;
    id<MTLLibrary> library=[_device newLibraryWithURL:[NSURL fileURLWithPath:@(lib)] error:&failure];
    id<MTLFunction> sample=[library newFunctionWithName:@"gaia_shadow_color"];
    if(!sample) return NO;
    id<MTLComputePipelineState> colorPipe=[_device newComputePipelineStateWithFunction:sample error:&failure];
    const BOOL allowStencil=depth && !g3GaiaBenchStencilChanged &&
        g3GaiaBenchDepthFrame==frame && depth.textureType==MTLTextureType2DMultisample &&
        depth.sampleCount==2 && depth.width==1280 && depth.height==720 &&
        depth.pixelFormat==MTLPixelFormatDepth32Float_Stencil8;
    id<MTLTexture> stencil=allowStencil ? [depth newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8] : nil;
    id<MTLFunction> stencilFunction=stencil ? [library newFunctionWithName:@"gaia_shadow_stencil"] : nil;
    id<MTLComputePipelineState> stencilPipe=stencilFunction ?
        [_device newComputePipelineStateWithFunction:stencilFunction error:nil] : nil;
    // Candidate ground landmarks from the authentic earlier Gaia frame;
    // these are not certified feet coordinates until the same output is reviewed.
    const simd_uint2 *xy=g3GaiaBenchPoints;
    const uint32_t count=sizeof g3GaiaBenchPoints/sizeof *xy;
    id<MTLBuffer> points=[_device newBufferWithBytes:xy length:sizeof(g3GaiaBenchPoints) options:MTLResourceStorageModeShared];
    id<MTLBuffer> size=[_device newBufferWithBytes:&count length:sizeof(count) options:MTLResourceStorageModeShared];
    id<MTLBuffer> values=[_device newBufferWithLength:sizeof(simd_float4)*count options:MTLResourceStorageModeShared];
    id<MTLBuffer> stencilValues=stencilPipe ?
        [_device newBufferWithLength:sizeof(simd_uint4)*count options:MTLResourceStorageModeShared] : nil;
    id<MTL4CommandBuffer> cmd=[_device newCommandBuffer];
    id<MTL4CommandAllocator> allocator=[_device newCommandAllocator];
    id<MTLResidencySet> set=[_device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&failure];
    MTL4ArgumentTableDescriptor *layout=[MTL4ArgumentTableDescriptor new];
    layout.maxBufferBindCount=3;
    layout.maxTextureBindCount=2;
    id<MTL4ArgumentTable> t=[_device newArgumentTableWithDescriptor:layout error:&failure];
    id<MTL4ArgumentTable> st=stencilValues ? [_device newArgumentTableWithDescriptor:layout error:nil] : nil;
    if(!colorPipe || !points || !size || !values || !cmd || !allocator || !set || !t) return NO;
    NSMutableArray *retained=[NSMutableArray arrayWithArray:@[ms,resolved,points,size,values,cmd,allocator,set,t,colorPipe]];
    for(id<MTLAllocation> a in @[ms.parentTexture ?: ms,resolved.parentTexture ?: resolved,points,size,values])
        [set addAllocation:a];
    const BOOL readStencil=st && stencil && stencilPipe && stencilValues;
    if(readStencil) {
        [set addAllocation:depth]; [set addAllocation:stencilValues];
        [retained addObjectsFromArray:@[depth,stencil,stencilValues,st,stencilPipe]];
    }
    [set commit];
    [cmd beginCommandBufferWithAllocator:allocator];
    [cmd useResidencySet:set];
    id<MTL4ComputeCommandEncoder> e=[cmd computeCommandEncoder];
    if(!e) { [cmd endCommandBuffer]; return NO; }
    orderedCompute(e);
    [t setAddress:points.gpuAddress atIndex:0];
    [t setAddress:values.gpuAddress atIndex:1];
    [t setAddress:size.gpuAddress atIndex:2];
    [t setTexture:ms.gpuResourceID atIndex:0];
    [t setTexture:resolved.gpuResourceID atIndex:1];
    [e setComputePipelineState:colorPipe]; [e setArgumentTable:t];
    [e dispatchThreads:MTLSizeMake(count,1,1) threadsPerThreadgroup:MTLSizeMake(count,1,1)];
    if(readStencil) {
        [st setAddress:points.gpuAddress atIndex:0];
        [st setAddress:stencilValues.gpuAddress atIndex:1];
        [st setAddress:size.gpuAddress atIndex:2];
        [st setTexture:stencil.gpuResourceID atIndex:0];
        [e setComputePipelineState:stencilPipe]; [e setArgumentTable:st];
        [e dispatchThreads:MTLSizeMake(count,1,1) threadsPerThreadgroup:MTLSizeMake(count,1,1)];
    }
    [e endEncoding]; [cmd endCommandBuffer];
    if(![self submit:cmd retaining:retained error:&failure]) return NO;
    const simd_float4 *p=values.contents;
    const simd_uint4 *z=readStencil ? stencilValues.contents : NULL;
    for(unsigned i=0;i<count;++i)
        if(p[i].w==1)
            fprintf(stderr,"gaia-shadow-point frame=%u x=%u y=%u map=%llu producer=%u resolve=%u "
                "ms0=%.6f ms1=%.6f single=%.6f stencil_known=%u stencil0=%u stencil1=%u "
                "front=%x back=%x control=%x stencil_phase=post-consumer roi_verified=0\n",
                frame,xy[i].x,xy[i].y,(unsigned long long)stamp.mapping,producer,resolveEvent,
                p[i].x,p[i].y,p[i].z,z && z[i].w==1,z ? z[i].x : 0,z ? z[i].y : 0,
                g3GaiaBenchFront,g3GaiaBenchBack,g3GaiaBenchControl);
    return YES;
}
#endif

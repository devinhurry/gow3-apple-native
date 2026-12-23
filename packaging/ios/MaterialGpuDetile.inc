// SPDX-License-Identifier: GPL-2.0-or-later
// Inspired by PS4 Native's guarded upload lane (40062a1, Draw.mm 6602–6633).
// The kernel below implements this project's existing Thin1D RGBA8 Morton
// formula, on the same immutable CPU snapshot as the fallback.
static NSString *const g3DetileSource=
@"#include <metal_stdlib>\n"
@"using namespace metal;\n"
@"uint bits(uint x){return (x&1)|((x&2)<<1)|((x&4)<<2);}\n"
@"kernel void g3_detile(device const uint *src [[buffer(0)]], device uint *dst [[buffer(1)]],"
@"constant uint4 &p [[buffer(2)]], uint2 xy [[thread_position_in_grid]]) {"
@"if(xy.x>=p.x||xy.y>=p.y)return;"
@"uint i=64*((xy.y/8)*p.z+xy.x/8)+bits(xy.x)+(bits(xy.y)<<1);"
@"dst[xy.y*p.w+xy.x]=src[i];}\n";

- (unsigned)g3UploadMaterial:(id<MTLTexture>)image address:(uintptr_t)address
                         size:(NSUInteger)size width:(unsigned)w height:(unsigned)h tiles:(unsigned)tiles {
    if (_pass) return 1;  // Never insert an encoder into a live render pass.
    id<MTL4CommandBuffer> commands=_replay.commands;
    id<MTLResidencySet> set=_replay.residency;
    if (!commands || !set) return 2;
    static id<MTLDevice> device;
    static id<MTLComputePipelineState> pipeline;
    if (device!=_device) {
        device=_device;
        id<MTLLibrary> lib=[device newLibraryWithSource:g3DetileSource options:nil error:NULL];
        id<MTLFunction> fn=[lib newFunctionWithName:@"g3_detile"];
        pipeline=fn ? [device newComputePipelineStateWithFunction:fn error:NULL] : nil;
    }
    if (!pipeline) return 3;
    const unsigned row=((w*4+255)&~255u);
    id<MTLBuffer> src=[device newBufferWithLength:size options:MTLResourceStorageModeShared];
    id<MTLBuffer> dst=[device newBufferWithLength:(NSUInteger)row*h options:MTLResourceStorageModePrivate];
    uint32_t p[]={w,h,tiles,row/4};
    id<MTLBuffer> params=[device newBufferWithBytes:p length:sizeof p options:MTLResourceStorageModeShared];
    MTL4ArgumentTableDescriptor *desc=[MTL4ArgumentTableDescriptor new];
    desc.maxBufferBindCount=3;
    id<MTL4ArgumentTable> table=[device newArgumentTableWithDescriptor:desc error:NULL];
    if (!src || !dst || !params || !table || !g3Read(address,src.contents,size)) return 4;
    [table setAddress:src.gpuAddress atIndex:0];
    [table setAddress:dst.gpuAddress atIndex:1];
    [table setAddress:params.gpuAddress atIndex:2];
    id<MTL4ComputeCommandEncoder> e=[commands computeCommandEncoder];
    if (!e) return 5;
    [set addAllocation:src];
    [set addAllocation:dst];
    [set addAllocation:params];
    [set addAllocation:image];
    orderedCompute(e);
    [e setComputePipelineState:pipeline];
    [e setArgumentTable:table];
    [e dispatchThreadgroups:MTLSizeMake((w+7)/8,(h+7)/8,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    [e endEncoding];
    [_replay encoded:@[commands,set,src,dst,params,table,pipeline,image]];
    e=[commands computeCommandEncoder];
    if (!e) return 5;
    orderedCompute(e);
    [e copyFromBuffer:dst sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:0
        sourceSize:MTLSizeMake(w,h,1) toTexture:image destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake(0,0,0)];
    [e endEncoding];
    return 0;
}

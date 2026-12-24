// SPDX-License-Identifier: GPL-2.0-or-later
// Adapted from ps4-native-mac 40062a1, 3rdparty/gcn-recompiler/tools/gcn_test.mm,
// WithFooter and SelfTest (interpolate param0, sample, export MRT0). No game data.
#import <Foundation/Foundation.h>
#include "LiveLibrary.h"
#include <cassert>
#include <cstring>
#include <vector>

static constexpr uint64_t address=0x300000, program=0x1234567890abcdef;
struct Memory {
    std::vector<uint32_t> data;
    bool mapped=true;
    static bool read(void *ctx,uint64_t addr,void *out,uint64_t size) {
        auto &mem=*static_cast<Memory *>(ctx);
        uint64_t offset=addr-address, total=mem.data.size()*4;
        if (!mem.mapped || offset>total || size>total-offset) return false;
        std::memcpy(out,reinterpret_cast<const uint8_t *>(mem.data.data())+offset,size);
        return true;
    }
};

int main() { @autoreleasepool {
    for (unsigned misalignment=0;misalignment<4;++misalignment) {
        uintptr_t addr=0x1000+misalignment;
        size_t bytes=7;
        uint32_t bound=0;
        assert(g3LiveBufferRange(&addr,&bytes,&bound));
        assert(addr==0x1000 && bound==7+misalignment);
        assert(bytes==(misalignment ? ((bound+3)&~3u) : 7));
    }
    // Set IMAGE_SAMPLE.DA to let the descriptor select array addressing.
    Memory mem{{0xbeeb03ff,7,0xC8080000,0xC8090001,0xC80C0100,0xC80D0101,0xC8100200,
        0xC8110201,0xC8140300,0xC8150301,0xF0804F00,0x00610602,
        0xBF8C0000,0xF800180F,0x09080706,0xBF810000,0,0,64<<8,0,
        uint32_t(program),uint32_t(program>>32),0,0}};
    std::memcpy(&mem.data[16],"OrbShdr\7",8);
    uint32_t c[1024]{},s[1024]{};
    s[8]=address>>8;
    s[10]=2;
    s[11]=16<<1;
    c[0x1b3]=c[0x1b4]=2;
    c[0x1b6]=1;
    c[0x1c5]=9;
    c[0x202]=0xcc0010; // CB_COLOR_CONTROL normal, copy
    c[0x318]=0x6000;
    c[0x31c]=0x28828;
    c[0x8e]=c[0x8f]=15;
    uint32_t *tex=s+12+4;
    tex[0]=0x4000; tex[1]=0x00a00000; tex[2]=0x003fc0ff;
    tex[3]=0x90000fac; tex[4]=0x001fe000;
    tex[9]=0x00fff000; tex[10]=(1<<20)|(1<<22);
    G3LiveCache *cache=g3LiveCreate();
    assert(cache);
    G3Stage stage{};
    G3LiveResult first{},again{},other{};
    char why[512]{};
    auto resolve=[&](G3LiveResult *out) {
        bool ok=g3LiveResolve(cache,G3LiveCompileIfMissing,false,program,c,s,Memory::read,&mem,&stage,out,why,sizeof(why));
        if (!ok) fprintf(stderr,"resolve: %s\n",why);
        return ok;
    };
    auto probe=[&](G3LiveResult *out) {
        return g3LiveResolve(cache,G3LiveLookupOnly,false,program,c,s,Memory::read,&mem,&stage,out,nullptr,0);
    };
    assert(!probe(&again) && !again.token);
    assert(resolve(&first) && first.translated && first.token);
    assert(stage.images==1 && stage.samplers==1);
    assert(stage.descriptors[stage.imageAt[0]]==0x4000);
    assert(strstr(first.source,"texture2d<") && strstr(first.source,"[[texture(0)]]"));
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    assert([device supportsFamily:MTLGPUFamilyMetal4]);
    NSError *error=nil;
    auto compiler=[device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
    NSCache *libraries=[NSCache new];
    id<MTLLibrary> metal=g3LiveLibrary(compiler,libraries,first,&error);
    if (!metal) NSLog(@"%@",error);
    assert(metal);
    // Relocate a texture without changing its type. The shader is reused,
    // but the descriptor and bound guest address must be fresh.
    tex[0]=0x5000;
    assert(resolve(&again) && !again.translated && first.token==again.token);
    assert(g3LiveLibrary(compiler,libraries,again,&error)==metal);
    assert(stage.descriptors[stage.imageAt[0]]==0x5000);
    // A view with a different specialization cannot hit the stale entry.
    tex[3]=0xd0000fac;
    tex[4]|=1;
    assert(!probe(&other) && !other.token);
    assert(resolve(&other) && other.translated && first.token!=other.token);
    assert(strstr(other.source,"texture2d_array<"));
    assert(g3LiveLibrary(compiler,libraries,other,&error)!=nil);
    tex[3]=0x90000fac;
    tex[4]&=~1u;
    assert(probe(&again) && again.token==first.token && !again.translated);
    // The same ID cannot select a stale translation for different code.
    mem.data[5]^=1;
    assert(!probe(&other) && !other.token);
    mem.data[5]^=1;
    assert(probe(&other) && other.token==first.token);
    mem.data[20]^=1;
    assert(!resolve(&other) && !other.token);
    mem.data[20]^=1;
    mem.mapped=false;
    assert(!resolve(&other) && !other.token);
    g3LiveDestroy(cache);
    puts("Metal 4 compile, reuse, fresh descriptors, view change, corrupt footer and unmapped source passed");
} }

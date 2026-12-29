// SPDX-License-Identifier: GPL-2.0-or-later
#include "PostCoverage.h"
#include "GradeFetch.h"
#include <assert.h>
#include <math.h>

static void grade(void) {
    uint32_t context[0x200]={0};
    G3Draw d={.vs=0xa8c2265f3167b1ca,.ps=0xa8c2265fd27a6203,.width=1280,.height=720,
              .index_count=3,.instances=1,.context=context,.address=0x123400};
    float vp[]={640,640,-360,360};
    uint32_t scene[]={0x1234,0xa00000,0xb3c4ff,0x94a00f2e,0x9fe000,0,0,0};
    uint32_t lut[]={0,0xa00000,0x7c01f,0xa4800fac,0x3e01f};
    uint32_t sampler[]={0x12,0,0x2500000,0};
    assert(g3GradeDraw(&d,vp,scene,sampler,lut));
    for (unsigned i=0;i<8;++i) {
        scene[i]^=1;
        assert(!g3GradeDraw(&d,vp,scene,sampler,lut));
        scene[i]^=1;
    }
    sampler[2]^=1<<20;
    assert(!g3GradeDraw(&d,vp,scene,sampler,lut));
    sampler[2]^=1<<20;
    vp[3]+=0.5f;
    assert(!g3GradeDraw(&d,vp,scene,sampler,lut));
    vp[3]-=0.5f;
    d.instances=2;
    assert(!g3GradeDraw(&d,vp,scene,sampler,lut));
    float v[3][5]={{-1,3,1,0,-1},{3,-1,1,2,1},{-1,-1,1,0,1}};
    assert(g3GradeStream(v,20,0) && g3GradeStream(&v[0][3],20,1));
    v[1][3]+=1.f/1280;
    v[0][2]=0;
    assert(!g3GradeStream(v,20,0) && !g3GradeStream(&v[0][3],20,1));
    float m[]={1,0,0,0, 0,1,0,0, 0,0,1,1, 0,0,0,0};
    assert(g3GradeTransform(m,sizeof(m)) && !g3GradeTransform(m,sizeof(m)-4));
    m[12]=0.001f;
    assert(!g3GradeTransform(m,sizeof(m)));
}

int main(void) {
    grade();
    G3Draw d={.width=1280,.height=720,.vs=0x2bde139b2d7fe5be,.ps=0x2bde139bde4ef56e};
    assert(g3PostCoverage(&d)==G3FillColor);
#define REJECT(field, value) do { G3Draw x=d; x.field=value; assert(!g3PostCoverage(&x)); } while (0)
    REJECT(texture,(const uint8_t *)"a");
    REJECT(post_blend,1);
    REJECT(post_inputs,2);
    REJECT(second,1);
    REJECT(gpu_predicate,1);
    REJECT(samples_passed,1);
    REJECT(context,d.color);
    REJECT(vertex_count,2);
    REJECT(ps,d.ps ^ 1);
    REJECT(vs,d.vs ^ 1);
    d=(G3Draw){.width=640,.height=360,.vs=0x29966d1b47a9adb1,.ps=0x29966d1be34790b4,
               .input_z=1,.output_z=2,.input_stencil=3,.vertices={-1,1,-1,-3,3,1}};
    assert(g3PostCoverage(&d)==G3MotionColor);
    assert(g3DirectDepthSamples(&d,true,false,false)==1);
    assert(g3DirectDepthSamples(&d,true,true,false)==1);
    assert(g3DirectDepthSamples(&d,false,true,false)==2);
    assert(!g3DirectDepthSamples(&d,false,true,true));
    assert(!g3DirectDepthSamples(&d,false,false,false));
    assert(!g3DirectDepthSamples(&d,true,false,true));
    G3Draw alias=d;
    alias.output_z=d.input_z;
    assert(!g3DirectDepthSamples(&alias,true,false,false));
    assert(!g3DirectDepthSamples(&alias,false,true,false));
    REJECT(input_stencil,0);
    REJECT(vertices[3],-2.99f);
    REJECT(vertices[5],NAN);
    d=(G3Draw){.width=1280,.height=720,.vs=0x782d705b3a537165,.ps=0x782d705bc1c01219,
               .input_z=1,.output_z=2,.vertices={-3,-1,1,3,1,-1}};
    assert(g3PostCoverage(&d)==G3DepthColor);
    assert(g3DirectDepthSamples(&d,true,false,false)==1);
    assert(g3DirectDepthSamples(&d,true,true,false)==1);
    assert(g3DirectDepthSamples(&d,false,true,false)==2);
    assert(!g3DirectDepthSamples(&d,false,true,true));
    G3Draw unknown=d;
    unknown.ps^=1;
    assert(!g3DirectDepthSamples(&unknown,true,false,false));
    REJECT(input_stencil,1);
    REJECT(output_z,0);
    REJECT(vertices[1],0);
    d=(G3Draw){.width=1280,.height=720,.vs=0x6d2dc8a4d84593a1,.ps=0x6d2dc8a47f6d9c23,
               .color_source=1,.vertex_count=4,.vertices={-1,-1,1,0,0,-1,1,1,0,0,1,-1,1,0,0,1,1,1,0,0}};
    assert(g3PostCoverage(&d)==G3OutputColor);
    REJECT(vertices[2],NAN);
    REJECT(vertices[7],1.01f);
    REJECT(vertices[6],.75f);
    REJECT(vertices[15],-1);
    REJECT(vertex_count,3);
    REJECT(vertex_bytes,64);

    uint32_t c[0x400]={0};
    g3ResetDrawScissors(c);
    c[0x8e]=c[0x8f]=15;
    float vp[]={640,640,-360,360,1,0};
    d=(G3Draw){.context=c,.width=1280,.height=720,.index_count=3,.instances=1,
               .vs=0x1b4f84d156d7530b,.ps=0x1b4f84d1cc5f5f9e};
    assert(g3GeometryCoverage(&d,vp,false)==G3FilterColor);
    d.instances=2;
    assert(!g3GeometryCoverage(&d,vp,false));
    d.instances=1;
    d.vs=0x6bd6064f77985107;
    d.ps=0x6bd6064f26080ea8;
    assert(g3GeometryCoverage(&d,vp,false)==G3RayColor);
    c[0x205]=2;
    assert(!g3GeometryCoverage(&d,vp,false));
    c[0x205]=6;
    assert(g3GeometryCoverage(&d,vp,false)==G3RayColor);
    vp[2]=360;
    assert(!g3GeometryCoverage(&d,vp,false));
    vp[2]=-360;
    c[0x205]=0;
    c[0x1e0]=1u<<30;
    assert(!g3GeometryCoverage(&d,vp,false));
    c[0x1e0]=0;
    c[0x8e]=7;
    assert(!g3GeometryCoverage(&d,vp,false));
    c[0x8e]=15;
    d.vs=0x475a41468b1a1fbc;
    d.ps=0x475a4146e3a74097;
    assert(!g3GeometryCoverage(&d,vp,true));
    c[0x8e]=c[0x8f]=255;
    assert(g3GeometryCoverage(&d,vp,true)==G3CompositeColor);
    c[0x1e1]=1u<<30;
    assert(!g3GeometryCoverage(&d,vp,true));
    c[0x1e1]=0;
    c[0x81]|=1;
    assert(!g3GeometryCoverage(&d,vp,true));
    g3ResetDrawScissors(c);
    vp[2]=359;
    assert(!g3GeometryCoverage(&d,vp,true));
    float v[]={-1,3,0,0,0, 3,-1,1,0,0, -1,-1,1,0,0};
    assert(g3PostPositions(v,20,true,true));
    assert(!g3PostPositions(v,8,true,true));
    v[7]=NAN;
    assert(!g3PostPositions(v,20,true,true));
    v[7]=0;
    const float reversed[]={-1,3,-1,-1,3,-1};
    assert(g3PostPositions(reversed,8,false,false));
    assert(!g3PostPositions(reversed,8,false,true));
    v[1]=1;
    assert(!g3PostPositions(v,20,true,true));
}

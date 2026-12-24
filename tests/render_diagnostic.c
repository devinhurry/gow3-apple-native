// SPDX-License-Identifier: GPL-2.0-or-later
#include "RenderDiagnostic.h"
#include <assert.h>
#include <pthread.h>

static void *later(void *unused) {
    (void)unused;
    g3_render_shader_failure(false,99,"missing-layout","descriptor-unmapped");
    g3_render_indexed_resource_failure(false,99,100,0,1,2,2,-1,-1);
    return NULL;
}

int main(void) {
    assert(!g3_render_readback_enabled(NULL));
    assert(!g3_render_readback_enabled("0"));
    assert(!g3_render_readback_enabled("true"));
    assert(g3_render_readback_enabled("1"));
    char report[512], tiny[1];
    g3_render_shader_reset();
    g3_render_shader_failure(false,42,"layout-rejected","vertex-input-incompatible");
    g3_render_shader_failure(true,0x3ea8243dc299f63dULL,"layout-rejected","reflection-layout-rejected");
    g3_render_compute_failure(3,true);
    g3_render_indexed_resource_failure(true,42,0x3ea8243dc299f63dULL,2,404,1,4,3,2);
    pthread_t other;
    assert(!pthread_create(&other,NULL,later,NULL));
    assert(!pthread_join(other,NULL));
    g3_render_shader_report(report,sizeof(report));
    assert(strstr(report,"vertex: 000000000000002a (layout-rejected; vertex-input-incompatible)"));
    assert(strstr(report,"fragment: 3ea8243dc299f63d (layout-rejected; reflection-layout-rejected)"));
    assert(strstr(report,"compute: 0000000000000003 (wrong-stage)"));
    assert(strstr(report,"variant=2 op=texture-type binding=4 expected=3 actual=2 location=Geometry.inc:404"));
    g3_render_shader_report(tiny,sizeof(tiny));
    assert(!tiny[0]);
    g3_render_shader_reset();
    g3_render_compute_rejection(4,G3ComputeIncompatible);
    g3_render_compute_rejection(4,G3ComputeDispatch);
    g3_render_shader_report(report,sizeof(report));
    assert(strstr(report,"compute: 0000000000000004 (incompatible-specialization)"));
    assert(!strstr(report,"missing-program"));
    g3_render_shader_reset();
    g3_render_indexed_resource_failure(false,7,8,0x201,429,3,0,-1,-1);
    g3_render_shader_report(report,sizeof(report));
    assert(strstr(report,"op=pipeline-create") && strstr(report,"vertex_variant=1 fragment_variant=2"));
    g3_render_shader_reset();
    g3_render_shader_failure(false,42,"translation-failed",NULL);
    g3_render_shader_failure(true,43,"metal-compile-failed",NULL);
    g3_render_shader_failure(false,42,"missing-program",NULL);
    g3_render_shader_report(report,sizeof(report));
    assert(strstr(report,"vertex: 000000000000002a (translation-failed)"));
    assert(strstr(report,"fragment: 000000000000002b (metal-compile-failed)"));
    assert(!strstr(report,"missing-program"));
    return 0;
}

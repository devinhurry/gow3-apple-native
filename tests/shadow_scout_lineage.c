// SPDX-License-Identifier: GPL-2.0-or-later
#include "ShadowScoutLineage.h"
#include <assert.h>
int main(void) {
    const G3ShadowStamp stamp={100,200,8,0,17};
    G3ShadowLineage q={.unique=true,.stored=true,.bindingUnique=true,.sameRoot=true,.typedView=true,
        .producer=stamp,.consumer=stamp,.producerOrder=9,.consumerOrder=12};
    assert(g3_shadow_lineage(q)==G3LineageProvisional);
    q.fullRoster=true;assert(g3_shadow_lineage(q)==G3LineageQualified);
    q.sameRoot=false;assert(g3_shadow_lineage(q)==G3LineageUnknown);
    q.resolved=q.sameResolve=true;q.resolve=stamp;q.resolveOrder=10;
    assert(g3_shadow_lineage(q)==G3LineageQualified);
    q.resolveOrder=12;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.resolveOrder=10;q.resolve.write++;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.resolve=stamp;q.consumer.lo++;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.consumer=stamp;q.consumer.mapping+=2;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.consumer=stamp;q.consumer.write++;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.consumer=stamp;q.consumer.version=1;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.consumer=stamp;q.ambiguous=true;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.ambiguous=false;q.foreign=true;assert(g3_shadow_lineage(q)==G3LineageRejected);
    q.foreign=false;q.bindingUnique=false;assert(g3_shadow_lineage(q)==G3LineageUnknown);
}

// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/ShadowScoutAttachment.h"
#include <assert.h>
int main(void) {
    assert(g3_shadow_attachment_match(false,false)==G3ShadowAttachNone);
    assert(g3_shadow_attachment_match(true,false)==G3ShadowAttachAddressOnly);
    assert(g3_shadow_attachment_match(false,true)==G3ShadowAttachRootOnly);
    assert(g3_shadow_attachment_match(true,true)==G3ShadowAttachExact);
    return 0;
}

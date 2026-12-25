// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>

typedef enum {
    G3ShadowAttachNone, G3ShadowAttachAddressOnly, G3ShadowAttachRootOnly, G3ShadowAttachExact
} G3ShadowAttachmentMatch;
static inline G3ShadowAttachmentMatch g3_shadow_attachment_match(bool address,bool root) {
    if(address && root) return G3ShadowAttachExact;
    if(address) return G3ShadowAttachAddressOnly;
    if(root) return G3ShadowAttachRootOnly;
    return G3ShadowAttachNone;
}

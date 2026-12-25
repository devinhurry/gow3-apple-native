// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string.h>

/* Exact app volume spellings only; no basename matching, and no path
 * normalization that the mounted image's own search didn't perform. */
static inline unsigned g3OpeningIOMember(const char *guest) {
    if (!guest) return 0;
    if (!strncmp(guest,"/app0/",6)) guest+=6;
    else if (!strncmp(guest,"/hostapp/",9)) guest+=9;
    else if (*guest=='/') return 0;
    static const char *const candidates[]={
        "EXEC/CINEMATICS/OPENINGCREDITS.BSF","EXEC/CINEMATICS/OPENINGINT.BSF",
        "EXEC/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGCREDITS.XVAG",
        "EXEC/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG",
        "ENGLISH/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGCREDITS.XVAG",
        "ENGLISH/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG",
        "JAPANESE/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGCREDITS.XVAG",
        "JAPANESE/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG",
    };
    for (unsigned i=0;i<sizeof(candidates)/sizeof(*candidates);++i)
        if (!strcmp(guest,candidates[i])) return i+1;
    return 0;
}

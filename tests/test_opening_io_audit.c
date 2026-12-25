// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/OpeningIOAudit.h"
#include <assert.h>

int main(void) {
    assert(g3OpeningIOMember("/app0/EXEC/CINEMATICS/OPENINGCREDITS.BSF")==1);
    assert(g3OpeningIOMember("/hostapp/EXEC/CINEMATICS/OPENINGINT.BSF")==2);
    assert(g3OpeningIOMember("EXEC/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG")==4);
    assert(g3OpeningIOMember("ENGLISH/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG")==6);
    assert(g3OpeningIOMember("JAPANESE/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGINT.XVAG")==8);
    assert(!g3OpeningIOMember("/data/EXEC/CINEMATICS/OPENINGINT.BSF"));
    assert(!g3OpeningIOMember("OTHER/OPENINGINT.BSF"));
    assert(!g3OpeningIOMember("EXEC/CINEMATICS/OPENINGINT.BSF.extra"));
    assert(!g3OpeningIOMember("EXEC/CINEMATICS/../CINEMATICS/OPENINGINT.BSF"));
    return 0;
}

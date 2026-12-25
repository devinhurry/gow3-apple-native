// SPDX-License-Identifier: GPL-2.0-or-later
#include "../packaging/ios/OpeningDispatchAudit.h"
#include <assert.h>

int main(void) {
    assert(g3OpeningDispatchSelected(0x100000000,0x1001ea777,932));
    assert(g3OpeningDispatchSelected(0x100000000,0x1001ea777,850));
    assert(g3OpeningDispatchSelected(0x100000000,0x1001ea777,1000));
    assert(!g3OpeningDispatchSelected(0x100000000,0x1001ea777,849));
    assert(!g3OpeningDispatchSelected(0x100000000,0x1001ea777,1001));
    assert(!g3OpeningDispatchSelected(0x100000000,0x1001ea776,932));
    assert(!g3OpeningDispatchSelected(0x100000000,0x1ea777,932));
    return 0;
}

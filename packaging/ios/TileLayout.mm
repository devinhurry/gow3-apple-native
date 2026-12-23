// SPDX-License-Identifier: GPL-2.0-or-later
// The unchanged ps4-native-mac/shadPS4 tiler is included below. This adapter
// keeps validation and the C ABI separate from the upstream source extracts.
#include "TileLayout.h"
#include <dispatch/dispatch.h>
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

namespace {
namespace ps4gnm {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "third_party/ps4-native-mac/ps4_gnm_tile_types.inc"
#include "third_party/ps4-native-mac/ps4_gnm_tile_impl.inc"
#pragma clang diagnostic pop
}

static_assert(sizeof(unsigned) == 4, "the tile API requires 32-bit unsigned");

// Validate arithmetic BEFORE entering the upstream layout code: that code's
// single-mip size is stored in uint32_t and its alignment uses uint32_t sums.
static bool prepare(unsigned mode, unsigned width, unsigned height, unsigned pitch, unsigned bpp,
                    ps4gnm::SurfaceDesc *desc, ps4gnm::SurfaceLayout *layout, unsigned *stride) {
    if ((mode != 10 && mode != 14) || !width || !height || pitch < width ||
        (bpp != 8 && bpp != 16 && bpp != 32 && bpp != 64 && bpp != 128)) return false;
    ps4gnm::SurfaceDesc d{};
    d.tile_mode = static_cast<ps4gnm::TileMode>(mode);
    d.width = width; d.height = height; d.pitch = pitch; d.bpp = bpp;
    uint32_t macroWidth = 0, macroHeight = 0;
    ps4gnm::GetMacroTileExtents(d.tile_mode, bpp, 1, false, &macroWidth, &macroHeight);
    if (!ps4gnm::HasSingleBit(macroWidth) || !ps4gnm::HasSingleBit(macroHeight) ||
        pitch > UINT_MAX - (macroWidth - 1) || height > UINT_MAX - (macroHeight - 1)) return false;
    uint64_t paddedPitch = (uint64_t(pitch) + macroWidth - 1) & ~(uint64_t(macroWidth) - 1);
    uint64_t paddedHeight = (uint64_t(height) + macroHeight - 1) & ~(uint64_t(macroHeight) - 1);
    uint64_t row = paddedPitch * (bpp / 8);
    if (!row || row > UINT_MAX || paddedHeight > UINT_MAX / row) return false;
    ps4gnm::SurfaceLayout result{};
    if (!ps4gnm::ComputeSurfaceLayout(d, &result) || result.num_mips != 1 ||
        result.mips[0].pitch != paddedPitch || result.mips[0].height != paddedHeight ||
        result.mips[0].size != row * paddedHeight || result.total_size != row * paddedHeight) return false;
    *desc = d; *layout = result; *stride = static_cast<unsigned>(row);
    return true;
}

static bool separate(const void *a, const void *b, unsigned bytes) {
    uintptr_t x = reinterpret_cast<uintptr_t>(a), y = reinterpret_cast<uintptr_t>(b);
    if (!a || !b || x > UINTPTR_MAX - (bytes - 1) || y > UINTPTR_MAX - (bytes - 1)) return false;
    return x < y ? y - x >= bytes : x - y >= bytes;
}
} // namespace

extern "C" int g3_tile_layout(unsigned mode, unsigned width, unsigned height, unsigned pitch,
                              unsigned bpp, unsigned *stride, unsigned *size) {
    if (!stride || !size || stride == size) return 0;
    ps4gnm::SurfaceDesc desc;
    ps4gnm::SurfaceLayout layout;
    unsigned row;
    if (!prepare(mode, width, height, pitch, bpp, &desc, &layout, &row)) return 0;
    *stride = row;
    *size = layout.total_size;
    return 1;
}

extern "C" int g3_tile_copy(unsigned mode, unsigned width, unsigned height, unsigned pitch,
                            unsigned bpp, void *linear, void *tiled, unsigned size, int to_tiled) {
    if (to_tiled != 0 && to_tiled != 1) return 0;
    ps4gnm::SurfaceDesc desc;
    ps4gnm::SurfaceLayout layout;
    unsigned row;
    if (!prepare(mode, width, height, pitch, bpp, &desc, &layout, &row) || size < layout.total_size ||
        !separate(linear, tiled, layout.total_size)) return 0;
    uint8_t *l = static_cast<uint8_t *>(linear), *t = static_cast<uint8_t *>(tiled);
    if (to_tiled) return ps4gnm::TileSurface(desc, layout, l, layout.total_size, t, layout.total_size, 0, 1, false);
    return ps4gnm::DetileSurface(desc, layout, t, layout.total_size, l, layout.total_size, 0, 1, false);
}

extern "C" int g3_tile_offsets(unsigned mode, unsigned width, unsigned height, unsigned pitch,
                               unsigned bpp, unsigned x, unsigned y, unsigned w, unsigned h,
                               unsigned *offsets) {
    if (!offsets || !w || !h || x >= width || y >= height || w > width - x || h > height - y ||
        uint64_t(w) * h > SIZE_MAX / sizeof(*offsets)) return 0;
    size_t outputBytes = size_t(w) * h * sizeof(*offsets);
    if (reinterpret_cast<uintptr_t>(offsets) > UINTPTR_MAX - (outputBytes - 1)) return 0;
    ps4gnm::SurfaceDesc desc;
    ps4gnm::SurfaceLayout layout;
    unsigned row;
    if (!prepare(mode, width, height, pitch, bpp, &desc, &layout, &row)) return 0;
    for (unsigned dy = 0; dy < h; dy++) {
        for (unsigned dx = 0; dx < w; dx++) {
            uint64_t offset = ps4gnm::TiledElementOffset(desc, layout, 0, x + dx, y + dy, 0);
            if (offset > layout.total_size || bpp / 8 > layout.total_size - offset) return 0;
        }
    }
    for (unsigned dy = 0; dy < h; dy++)
        for (unsigned dx = 0; dx < w; dx++)
            offsets[uint64_t(dy) * w + dx] = static_cast<unsigned>(
                ps4gnm::TiledElementOffset(desc, layout, 0, x + dx, y + dy, 0));
    return 1;
}

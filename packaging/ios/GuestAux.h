// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Buffer 0 of the converted guest library. Match DefinePushDataBlock in
// spirv_emit_context.cpp, including the last two buffer-offset words.
typedef struct {
    float viewport[4];
    uint32_t userData[16], bufferOffsets[10], motionParam;
    uint32_t sceneSize, logicalSceneSize, logicalImageSizes[128];
    uint32_t padding[31];
} G3GuestAux;

_Static_assert(offsetof(G3GuestAux,sceneSize)==124 && offsetof(G3GuestAux,logicalSceneSize)==128 &&
               offsetof(G3GuestAux,logicalImageSizes)==132 && sizeof(G3GuestAux)==768,
               "guest shader AuxData layout");

// Each AOT profile renders at its own guest dimensions. FragCoord needs a
// nonzero 1:1 ratio. Leave the zero-initialized logical image sizes alone:
// zero requests the physical view size. The shader indexes that array by
// unified descriptor binding, which can differ from the Metal texture slot.
static inline bool g3GuestScene(G3GuestAux *aux, size_t width, size_t height) {
    if (!width || !height || width>UINT16_MAX || height>UINT16_MAX) return false;
    aux->sceneSize=aux->logicalSceneSize=(uint32_t)(width | (height<<16));
    return true;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#if G3_AIR_WIDE_1680_AFTER_RECT && (!G3_AIR_WIDE_1680_METADATA || !G3_AIR_WIDE_1680_FIRST_DRAW)
#error post-rectangle observation requires the distinct 1680 one-draw path
#endif
#if G3_AIR_WIDE_1680_METADATA && G3_AIR_NATIVE_43_METADATA
#error exactly one isolated native aspect may own the packet observer
#endif
#if G3_AIR_WIDE_1680_METADATA || G3_AIR_NATIVE_43_METADATA
#define G3_AIR_NATIVE_METADATA 1
#if G3_AIR_WIDE_1680_METADATA && G3_AIR_WIDE_WIDTH==1680 && G3_AIR_WIDE_HEIGHT==720
#define G3_AIR_NATIVE_SCOPE_BYTES 5505024u
#define G3_AIR_NATIVE_TAG "air-1680"
#define G3_AIR_NATIVE_OBSERVED_DRAW "Air 1680 observed first stock draw; no dispatch"
#define G3_AIR_NATIVE_OBSERVED_COMPUTE "Air 1680 observed first stock dispatch; no dispatch"
#define G3_AIR_NATIVE_OBSERVED_EOP "Air 1680 EOP boundary; no write or ack"
#elif G3_AIR_NATIVE_43_METADATA && G3_AIR_WIDE_WIDTH==1280 && G3_AIR_WIDE_HEIGHT==960
#define G3_AIR_NATIVE_SCOPE_BYTES 4915200u
#define G3_AIR_NATIVE_TAG "air-native43"
#define G3_AIR_NATIVE_OBSERVED_DRAW "Air native4:3 observed first stock draw; no dispatch"
#define G3_AIR_NATIVE_OBSERVED_COMPUTE "Air native4:3 observed first stock dispatch; no dispatch"
#define G3_AIR_NATIVE_OBSERVED_EOP "Air native4:3 EOP boundary; no write or ack"
#else
#error metadata must match an observed native registration profile
#endif
#if !G3_AIR_WIDE_REGISTRATION || G3_AIR_WIDE_FIRST_RECT || (!G3_AIR_WIDE_1680_METADATA && G3_AIR_WIDE_1680_FIRST_DRAW)
#error isolated observers must not overlap another stock diagnostic
#endif
#endif

# Metal 4 bounded index and upload experiments

All four switches default off. They are process options (not iPhone env.txt
options). Fixed outside the draw loop. No new online telemetry.

- `G3_INDEX_RANGE_STATS=1`: log each 4096 indexed draws, exact scanned count
  and CPU bound measurement sampled every 32 draws. The sample measures bound
  computation only, not acquiring the backing or copying a fallback snapshot.
- `G3_INDEX_RANGE_MEMO=1`: only bound the existing immutable arena fallback,
  up to 16 KiB of index bytes. Require exact byte equality, width, count and
  signed base for a cached bound; GPU submission and attribute/skin input
  bounds remain unchanged. Live zero-copy indices retain the original scan.
- `G3_MATERIAL_DETILE_STATS=1`: log each 4096 sampled material early-cache
  lookups, valid hits/misses, eligible uploads, fallback reasons, CPU path
  thread time, source bytes versus encoded GPU output bytes. Stale reupload
  denotes a stale cache object, not evicted/unknown entries; compare existing
  diagnostic exact-key repeat counters for broader repeat evidence.
- `G3_MATERIAL_GPU_DETILE=1`: eligible tile 13 RGBA8 linear/sRGB, one mip,
  one layer, 256 KiB–8 MiB padded source, no exact surface owner or open
  geometry pass. Both paths snapshot the same guest memory; production
  residency/physical overlap invalidation is retained. Use the existing
  replay queue/barriers and no CPU readback. BC, mips, arrays, other tiling
  and active-pass cases retain the CPU uploader. Rate comparison must first
  verify actual hits/eligible copies and samples in the scored window.

Standalone tests (no game/phone):
```
xcrun clang -std=c11 -I packaging/ios tests/index_range_memo.c -o /tmp/g3-index-fixture
/tmp/g3-index-fixture
xcrun clang -fobjc-arc -fblocks -framework Foundation -framework Metal -I packaging/ios tests/material_gpu_detile.m -o /tmp/g3-detile-fixture
/tmp/g3-detile-fixture
```

The Metal fixture includes the actual production uploader and checks every
RGBA byte for odd sizes/padded pitch, including sRGB without numeric
conversion; checks active-pass refusal. It does not predict eligibility or
speed in gameplay. Upstream reference for the upload strategy: PS4 Native
`40062a1`, `ps4_gnm_draw.mm:6602–6633`.

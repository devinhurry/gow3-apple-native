# PM4 indirect command buffers

Copied without changes from [ps4-native-mac](https://github.com/manjarqo/ps4-native-mac/tree/40062a1a9fb4dfa06d14e2a4447f8800ec963181) at 40062a1a9fb4dfa06d14e2a4447f8800ec963181.
The source paths are `pkg/runtime/modules/libSceGnmDriver/ps4_gnm_ib.h`,
`tests/host/gnm_ib_chain_test.cc` and `LICENSE`.

# Surface tiling extracts

`ps4_gnm_tile_types.inc` and `ps4_gnm_tile_impl.inc` contain unmodified,
contiguous source ranges from the same `40062a1a9fb4dfa06d14e2a4447f8800ec963181`
checkout. The upstream source includes its shadPS4 attribution and is covered
by the adjacent GPL-2.0-or-later `LICENSE`.

- `ps4_gnm_tile_types.inc`: `pkg/runtime/modules/libSceGnmDriver/ps4_gnm_resources.h`
  lines 1–23 and 211–347.
- `ps4_gnm_tile_impl.inc`: `pkg/runtime/modules/libSceGnmDriver/ps4_gnm_resources.mm`
  lines 1–15, 48–59 and 580–1505.

Includes, namespace context, input validation and the C interface live outside
this directory in `packaging/ios/TileLayout.mm` and `TileLayout.h`.

# CP DMA

The decoder, fill and copy bodies are exact slices of
`pkg/runtime/modules/libSceGnmDriver/ps4_gnm_metal.mm` at the same revision.
`dma_decode.inc` contains lines 529–536 and 539–540, `dma_fill.inc`
557–565, `dma_copy.inc` 577–587. The iOS adapter resolves the sparse VM,
waits for conflicting GPU work and notifies the physical index. GDS and
register transfers require separate handling.

`validate_submit.inc` is the original submit validation at lines
1208–1224 of `pkg/runtime/modules/libSceGnmDriver/ps4_gnmdriver.c`.
The packet byte limit applies to individual DCBs and CCBs. The guest
can submit more than 64 of them in the same call.

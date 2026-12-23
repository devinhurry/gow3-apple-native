# nxnative reuse

The upstream source is [seedds/nxnative at 0c679a982d70d043a5d824ca625557f18e237d4c](https://github.com/seedds/nxnative/tree/0c679a982d70d043a5d824ca625557f18e237d4c).
See LICENSE for the MIT terms and authorship.

The headers and their tests are byte-for-byte imports. The two slices in
`vrange.inc` are lines 1743–1752 and 1760–1846 of `dm/gfx/nvn/nvn_mtl.m`
(blob `f19bfd6843d5bbd4a2c655b294b784edf5336772`). They contain the range
types and the cell, insertion and removal routines. The omitted lines
instantiate Switch-specific global pools. PS4 adaptation lives outside
this directory.

The encoder extracts use the same blob, without formatting changes. Ranges
are inclusive and in original order.

| File | Lines in nvn_mtl.m | Purpose |
| --- | --- | --- |
| encoder.inc | 3781–3793, 11523–11530 | Metal 4 wrappers and encoder shadow |
| dynamic.inc | 11528–11529 | Same mask constants for the C register decoder |
| argument.inc | 190–191, 194, 3825–3830, 3837–3849 | Vertex and fragment argument table updates |
| apply.inc | 33795, 33807, 33812, 33820–33823, 33825, 33833, 33835–33836, 33844–33845, 33873–33874, 33877, 33880–33882 | Apply changed state after translating guest values |

The adapter supplies PS4 values before the state comparisons. NVN mesh
batches, command capture, vertex stride overrides, origin swizzles and
Switch-specific depth workarounds have no counterpart in this draw path.

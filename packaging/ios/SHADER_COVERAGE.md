# CUSA01740 offline shader coverage

Run these checks on the Mac with Xcode's iPhoneOS Metal tools. Keep the
inventory, manifests and reports in a private build directory. No input
requires a phone, a playthrough, an installed PSO cache or a capture of a
particular failure. The input is an already extracted local game.

## Reproduce

Set `GAME` to the full dump root containing `eboot.bin`, `EXEC` and `sce_sys`.
Use the paths in [PLAY.md](PLAY.md) for `OUT`, `IN` and `TN`. For a test suffix,
replace `IPA` with the actual unsigned filename. Generate the first two files
before compiling. Do not rebuild them from a compiler work directory.

```sh
mkdir -p "$OUT"
python3.12 -B packaging/ios/shader_inventory.py \
  --game "$GAME" --output "$OUT/inventory.json"
python3.12 -B packaging/ios/shader_requirements.py \
  --inventory "$OUT/inventory.json" --eboot "$GAME/eboot.bin" \
  --output "$OUT/required.json"

# Build the unsigned play app as described in PLAY.md.
IPA="$OUT/iOS-Play/GOW3-CUSA01740.ipa"
python3.12 -B packaging/ios/shader_coverage.py \
  --requirements "$OUT/required.json" --ipa "$IPA" \
  --shaders "$IN/shaders.img" --touchnx "$TN" --output "$OUT/coverage.json"
```

The first two commands write evidence even when it has known gaps. Only
the final command returns a coverage decision. A nonzero exit blocks
signing. A structurally invalid input may fail before a JSON report exists.
The play signer runs the same check on the unsigned archive before
`codesign`, and on the staged signed archive before publishing the file.
It compares the shader payload and pairing across signing. Its report sits
beside the unsigned archive. The separate `--check-release` mode still
checks distribution metadata only.

An alternative inventory input is `--rom "$ROM" --touchnx "$TN"` for a full,
uncompressed DMROMFS1 volume. This is useful for comparing WAD offsets and
content hashes. The prepared game volume excludes the executable and other
files. An image-only inventory cannot clear the release gate. Scan the
source dump for the complete input. Compressed ROM blocks must be checked
against their uncompressed sources.

## How to read a failure

1. Look up the 16-digit ID in `required.json` under `programs`. The record keeps
   every site, package name, stage, code and linked header hashes, usage
   slots and required descriptor addresses. Each file in `files` has its
   own hash, scope, parsing gaps and, where present, the linked technique
   entries. Preserve the fallback permutation and all material references.
   Identical code with different IDs still needs a route for each ID.
2. Read `coverage.json` under `issues`. A missing catalog row, missing
   program, absent first layout, absent export, incompatible stage and
   incorrect binding have separate reasons. An ID in `ids_with_artifacts`
   contributes to a count of IDs with some output. That count includes
   partial or unusable outputs.
3. Follow `variants[id][suffix]` to the selected bank, target name and layout.
   `functions[bank][target]` contains the final AIR stage, texture shapes,
   samplers and buffer slots. The guest bank resides in the paired
   `shaders.img`. The supplement comes from `__TEXT,__g3metal` in the IPA's
   arm64 executable. The audit uses iPhoneOS `metal-opt` on each bounded AIR
   module, checks the actual function table and module digest and matches
   entry metadata to the exported name and stage. It never loads a macOS
   library as a proxy for iOS.
4. Check `duplicate_inputs` for shadowed inputs. Precedence is unchanged.
   Differences in compiled source, normalized layout or fetch identity block
   acceptance. Identical repeated inputs remain visible. Older supplements
   without the compiler receipt cannot establish the compile step.

## Limits of a static result

The scanner reuses the bounded OrbShdr v7 and WAD parsers in
`packaging/macos/native`. It searches every regular file at byte granularity,
including files outside the usual WAD path. The signed-relative technique
vectors and linked header checks follow OlympusPort `contrato.cpp` at
`e172f79`. WAD material permutation numbers and GNM usage slots are kept
separate from Metal function suffixes and argument indices. The regional
executable digest must match the supported CUSA01740 profile before the
49 texture semantics are read. No per-gameplay shader ID is an input rule.

For direct image descriptors, join the technique slot to the semantic
dimension and GNM register. Follow its inline or extended descriptor
address through the effective G3L2, G3P2 or GSR2 layout to the actual AIR
argument. Buffer aliases follow `BindingPlan.h`. The indexed path starts
at recipe zero, prefers an available vertex clip function and respects the
fragment alias and its library. A nonzero fragment candidate with compatible
dimensions is not a proof of selection. Several candidates can have matching
types. The diagnostic opening override is outside the normal selection proof.

The scanner records every candidate, including potentially unused code.
DLC and bonus files have separate scope markers. Unsupported formats,
unresolved nested payloads, dynamic descriptor tables, vertex fetch domains,
compute dispatches, additional array or multisample views and incomplete
source coverage remain explicit blockers. Embedded executable programs may
lack a WAD header. Non-indexed routes require separate evidence. The receipt
binds the actual selected SPIR-V inputs and ABI data to the supplement.
It cannot establish correctness of the original GCN-to-SPIR-V translation.
No PSO combination enumeration is performed. Keep the terminal copy/export
error panel active for unproven draws.

## Tests

```sh
GOW3_TOUCHNX="$TN" python3.12 -B -m unittest discover -s tests -p 'test_ios_*.py'
```

The synthetic package test invokes the Apple toolchain, builds a tiny
arm64 iOS binary and checks a real paired image. Its dummy main has no
game renderer, so that test substitutes the game-specific symbol check.
The real IPA check retains the guard. The negative test removes an input,
its declaration, layout and linked function, then regenerates the catalog,
payload and pairing hashes. The unchanged independent requirement must
still fail. A separate two-variant test keeps both functions present and
checks a wrong 2D versus 2D-array selection with two different shader IDs.

## CUSA01740 check on 2026-12-24

Tested the supported regional executable, reported version 01.00, on a Mac
using the unsigned iPhoneOS play build based on `31388ea` with the compiler
receipt enabled. This build used the ordinary play profile, bundle build 8,
with the coverage-audit suffix. Neither the historical Build 14 IPA nor a
matching device session was available. All counts below describe this
particular source dump and package.

| Evidence | Result |
| --- | --- |
| Dump files scanned | 3,932 including 65 optional paths |
| Shared with the full local ROM | 3,892 files with matching content hashes |
| Bounded OrbShdr occurrences | 136,241 |
| Distinct IDs | 97,567 including 23 embedded in the executable |
| Distinct stage and code pairs | 27,960 |
| Guest, supplement and display exports | 1,363 / 386 / 3 |
| IDs with any artifacts | 904 |
| IDs without a corresponding entry | 96,663 |
| Unresolved input conflicts | 2 |
| Layouts rejected under indexed decoding | 9 |
| First selections with static type disagreements | 10 |

**Signing was blocked.** The missing list contains 48,331 vertex, 48,329
fragment and three compute IDs. Of those, 29,062 have a represented twin
with matching code, header and input digest, eight share only the stage and
code, and 67,593 have no code twin in the represented set. The report keeps
these lists under `families.missing_by_family`. None of these matches
automatically authorizes an alias. The number of reachable programs and
the set of all required views remain unproven.

All WAD IDs have linked stage header information in this scan. Gaps include
23 opaque files, 14 unresolved debug companion records in one WAD and the
23 executable programs without linked WAD headers. The report lists each
affected program and resource. A type disagreement can require inspection
of an intermediate view. It is not by itself a reproduction of a device fault.

The historical vertex ID `a5a3c083f47d0810` is present in the original WAD
and asset index, absent in the guest bank, and present with the original
and clip exports, layout and fetch record in this IPA's supplement. Its
paired fragment resolves through a guest alias. The old missing-program
report covered the runtime index and canonical library names. Without the
historical artifacts we cannot attribute the old omission to a specific
build step. For the earlier texture regression, the static 2D requirement
conflicts with the guest function ending in `_0` at AIR slot 3. Both `_1`
and `_2` have a 2D declaration at that slot. The current package routes
the default through `_2`. Neither ID controls the scanner or its decisions.

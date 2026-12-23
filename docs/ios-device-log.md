# Diagnostic log from the iPhone Files app

On iOS, after a crash, hang, missing import, or blank screen, open Files →
On My iPhone → GOW3 → `log.txt`. The previous launch or prior bounded
segment is in `log.prev.txt`. Export both immediately after reproducing
if possible. Each is at most 256 KiB; a new launch replaces the previous
history. Logs stay local. The Mac runner and its console behavior are
unchanged.

## What was migrated

Pin: nxnative `ae275e9e0`, `dm/ios/Sources/main.m:241–244` (`boot_env`).
It opens a new Documents log after rotating the previous one and routes
the line-buffered standard error stream before game startup. This port
uses the same early ordering in `packaging/ios/App.m::main` (before
`UIApplicationMain`, guest entry, or Metal). It adapts both Darwin C
standard streams (`fprintf(stderr, …)`, `printf`, related C stdio) to a
synchronous bounded sink. Unlike the upstream raw `freopen`, the sink
recognizes known host record formats and reconstructs useful numeric
fields; it never persists arbitrary console text. There is no background
pipe worker, backlog, or broad x86/guest stdout capture.

The resulting UTC log includes launch version/build, expected volumes,
ARM64 guest entry and module/init progress, numeric unresolved-import
slots, original grammar-valid GNM worker stops, packet opcode/offset,
wait/register-command mask, memory failures, VideoOut dimensions and
first flips, Metal stage/runtime error codes, PSO archive milestones,
and active/paused/drained/background transitions. Save paths, image names,
memory pointers, raw guest outcomes and labels, input, credentials,
exception strings, and frame-by-frame trace noise are not persisted.
Host C stdout/stderr and old levelled records share one timestamped file.
The first line notes if stdio capture could not initialize and structured
logging remains available. NSError/unstructured Objective-C console
strings stay out of the file; the relevant sites separately write
stable codes and counters. Recognized stdio categories have a per-session
rate cap in addition to file rotation.

Complete lines are written synchronously to the file before returning,
so a later blocked thread or abrupt app stop does not depend on flushing
an asynchronous collector. The explicit lifecycle and native uncaught
Objective-C exception checkpoints flush partial recognized diagnostics.
The operating system retains its own exception reporting and file
descriptors; low-level writes to fd 1/2, framework system logs, CPU signals,
and failures before startup are not universal crash coverage. No promise
is made that an interrupted file write or a power loss persists the last
line. There is no per-frame disk sync.

## Local validation

```sh
cd tests
python3.12 -B -m unittest -v test_ios_mobile_log test_ios_lifecycle test_ios_metal4
```

The Darwin fixture injects console output into both streams, verifies the
relative order, privacy and flood bounds, checks a visibly blocked
process before termination, then aborts another process after the last
line and confirms previous/current rollover. Lifecycle tests retain the
previous pause/resume and cap assertions. iPhone arm64 SDK syntax and
linked package checks are separate; this evidence is not an on-device
launch or Files-share test.

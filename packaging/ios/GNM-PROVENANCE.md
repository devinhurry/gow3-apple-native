# iPhone GNM worker diagnostic A/B (local only)

Do not mix with UB snapshots, VideoOut scheduling, PSO warming, or quality
changes. Same signed diagnostic, iPhone, opening assets, 720p 2×, cold PSO,
fresh replay argument, and valid 720-draw result with 38 battle ACKs.

Both arms use process env `G3_METAL_STATS=1` and `G3_GNM_CPU_PROVENANCE=1`.
Only arm B adds `G3_GNM_QOS_USER_INITIATED=1`. These are not env.txt flags.
Normal builds lack the experiment. Diagnostic QoS is unchanged unless both
flags are on. No guest priority, realtime, synchronization or system changes.

One summary per 60 completed jobs. Queue and worker QoS and thread
priority/policy are sampled, not P/E core placement or clock frequency.
Queue timing includes dispatch admission. Non-CPU work time is wall minus
thread CPU; sleep, blocking, preemption and measurement overhead can all
contribute. Jobs are not outputs and CPU/wall statistics do not add to GPU
or other wait metrics. Preserve and reject any replay abort.

For a separate sample, not an A/B result, verify this exact GOW3 PID and wait
for the heavy battle. Local xctrace help verifies this scoped syntax:
`xcrun xctrace record --template 'Time Profiler' --device "$UDID" --attach "$PID" --time-limit 12s --output "$NEW_TRACE"`.
Never record all processes or change trust/privacy settings automatically.

# TCC protected commit-memory service report (2026-10-22)

## Objective

The isolated commit network protects TCC traffic only as far as the Ruby
directory.  Previously, a commit installation and an ordinary read/write used
the same `requestToMemory` FIFO and the same memory port.  An ordinary backlog
could therefore delay the directory-install phase while a transaction held the
global commit token.

This change adds an opt-in, analysable service profile for the directory to
memory segment.  It does not change the default Basic/FIFO/Adaptive baseline.

## Implemented mechanism

- `TCC-dir.sm` owns two memory-request queues:
  - `requestToMemory` for ordinary reads and compatibility writes;
  - `commitRequestToMemory` for TCC commit installation writes.
- `AbstractController::serviceMemoryQueue()` applies fixed-priority,
  non-preemptive arbitration.  If both queue heads are ready, the commit queue
  wins.  A request already accepted by memory is not interrupted.
- The SLICC generator emits `getPriorityMemReqQueue()` for every controller;
  non-TCC controllers return `nullptr`.
- `--tcc-protected-commit-memory` is an admission-controlled profile.  It
  requires the already isolated commit network, one directory, one contiguous
  memory range, and `SimpleMemory`.
- `SimpleMemory.latency_var` is forced to zero.  The optional
  `--tcc-simple-memory-bandwidth` parameter makes the test service rate
  reproducible.

This is a bounded fixed-latency SimpleMemory model, not a claim that an
unmodified DRAM controller provides a hard real-time bound.

## Direct observability

The directory controller now reports:

- `ordinaryMemRequests`;
- `priorityMemRequests`;
- `priorityMemOverOrdinary`;
- `priorityMemBackpressure`;
- `maxPriorityMemQueueDelayCycles`.

`priorityMemOverOrdinary` increments only when a priority request is
successfully accepted while an ordinary request is also ready.  It is direct
evidence of the arbitration rule, not an inference from execution time.

## Reproducible experiment

Run:

```bash
bash util/tcc_experiments/run_tcc_protected_commit_memory.sh
```

The paired positive test uses `TimingSimpleCPU`, two cores, one directory,
SimpleNetwork Crossbar with one physical channel per vnet, one SimpleMemory,
zero random latency, and 1 GiB/s bandwidth.  The new
`tcc_memory_queue_contention_v25` microbenchmark uses disjoint address sets:
one core generates ordinary write-through traffic while the other performs 64
one-line transactions.  This isolates shared memory-port arbitration from
same-line TCC conflict or directory-state effects.

Both paired runs execute the same binary and configuration.  The only
mechanism switch is `--tcc-protected-commit-memory`.

| Metric | Shared FIFO baseline | Protected commit queue |
|---|---:|---:|
| Correct commits / aborts | 64 / 0 | 64 / 0 |
| `simTicks` | 17,381,000 | 9,746,500 |
| Total commit-wait cycles | 26,887 | 11,499 |
| Maximum commit-wait cycles | 442 | 221 |
| Maximum install-wait cycles | 386 | 165 |
| Priority memory requests | 0 | 64 |
| Priority wins over ready ordinary queue | 0 | 64 |
| Priority downstream backpressure events | 0 | 1 |
| Maximum priority queue delay | 0 | 76 cycles |

For this contention test, protection reduces total commit wait by 57.23%,
maximum commit wait by 50.00%, and maximum directory-install wait by 57.25%.
`simTicks` falls by 43.92%.  The latter is a latency-stress result, not a
general application speedup: the background core runs until the transactional
core finishes, so the protected run intentionally performs fewer background
writes.

## Test matrix

The script reports 6/6 PASS:

1. shared-FIFO baseline completes and emits no priority requests;
2. protected run completes, routes all 64 commit writes to the priority queue,
   and records 64 actual priority wins;
3. the existing two-core conflict case still produces two commits, one abort,
   and a correct retry;
4. protected memory without isolated commit transport is rejected;
5. a variable-service DRAM profile is rejected;
6. the currently unsupported multi-directory profile is rejected.

The previous isolated-network regression also remains 5/5 PASS with the new
feature disabled.

## Newly exposed, separate issue

The older `tcc_phase_collision_v25` test continuously performs compatibility
writes to the same line that a transaction commits.  With a single-service
SimpleMemory endpoint, the directory can remain in `W` while repeatedly
coalescing newer ordinary writes, so the same-line commit never reaches the
memory-queue arbitration point.  This is directory-state starvation, not
ordinary-versus-priority FIFO head-of-line blocking.  The protected memory
queue therefore does not claim to solve it.

The next minimal task is to add a bounded fairness rule at the directory `W`
state: once a commit for the active line is pending, stop admitting an
unbounded stream of newer compatibility writes, drain the finite buffered
write, then service the stalled commit.  That rule needs a dedicated progress
counter and the original same-line phase-collision regression.

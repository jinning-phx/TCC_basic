# TCC pre-token event-wakeup report (2026-10-17)

## 1. Motivation

After commit-data preparation moved before FIFO admission, STAMP Genome/16
completed correctly but performed 41,682 one-cycle preparation retry checks.
Those retries no longer extended token hold, but they were still avoidable
simulator events and obscured the actual source of pre-admission delay.

This stage first classifies every failed preparation attempt, then converts
the dominant owner-busy class from polling to release-event wakeup.

## 2. Layered preparation statistics

The following counters were added to `TCCSequencer`:

- `m_tcc_commit_prepare_owner_busy_waits`: another core owns the global
  commit path;
- `m_tcc_commit_prepare_line_source_waits`: a required partial-line baseline
  is unavailable or changes while being read;
- `m_tcc_commit_prepare_snapshot_races`: the commit sequence or a recorded
  line version changes during the complete snapshot build;
- `m_tcc_commit_prepare_owner_event_suspends`: owner-busy attempts suspended
  for an event;
- `m_tcc_commit_prepare_poll_fallbacks`: failures that retain one-cycle
  polling because no precise wakeup source is used.

On the unchanged Genome/16 configuration, the diagnostic run produced:

```text
total preparation retries = 41,682
owner busy               = 41,681 (99.9976%)
line source              = 1
snapshot race            = 0
```

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/stamp_genome_prepare_layers_p16_20261017
```

This establishes that commit-path ownership, not Ruby baseline lookup, was
the useful event-wakeup target for this workload.

## 3. Event-driven owner wait

When `prepareCommitData()` finds another commit owner and event-driven commit
is enabled, the sequencer now:

1. records an active pre-admission preparation wait;
2. leaves the transaction outside FIFO and without the token;
3. does not schedule a one-cycle retry event;
4. remains blocked at the architectural TCOMMIT boundary;
5. retries only after the existing `RubySystem::notifyTCCWaiters()` path is
   invoked by `tccReleaseCommit()` or an ownership-changing
   `tccCancelCommit()`.

No new Ruby protocol message or cache-controller state is required.  If
event-driven commit is disabled, or preparation fails for a baseline/source
reason, the existing one-cycle polling retry remains as a compatibility
fallback.

An invariant requires an event-driven owner waiter to be commit-waiting,
unprepared, and free of a simultaneous polling event.  Begin, abort, commit,
and clear paths reset the new state.

## 4. Verification

### 4.1 Build

```sh
scons build/X86_TCC_OPT/gem5.opt -j8
```

Result: PASS.

### 4.2 STAMP Genome, 16 cores

Configuration and workload are identical to the pre-token preparation run:

```text
X86_TCC_OPT, 16 TimingSimpleCPU cores, strict TCOMMIT boundary,
FIFO arbitration, backoff 8..512 with skew 7,
genome -g64 -s8 -n64 -t16
```

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/stamp_genome_prepare_event_p16_20261017
```

| Metric | Polling pre-token | Event wakeup | Change |
|---|---:|---:|---:|
| `simTicks` | 1,369,840,000 | 1,366,905,500 | -0.214% |
| Commits | 393 | 393 | unchanged |
| Aborts | 80 | 80 | unchanged |
| Preparation retry checks | 41,682 | 337 | **-99.19%** |
| Owner-event suspensions | 0 | 337 | event path exercised |
| Polling fallbacks | 41,682 | 0 | none observed |
| Preparation-wait cycles | 41,679 | 42,314 | +1.52% |
| Maximum preparation wait | 832 | 1,368 | increased |
| Maximum token hold | 424 | 488 | still below prior 612 |
| Unattributed token control | 0 | 0 | unchanged |
| H violations | 0 | 0 | unchanged |
| FIFO-WCL violations | 0 | 0 | unchanged |

The matching commit and abort counts make this a direct deterministic
comparison for this input.  The optimization removes redundant retry events
and slightly reduces simulated elapsed time.  It does not remove the actual
owner wait: preparation-wait cycles and the maximum wait did not improve.
Therefore this result must not be presented as an end-to-end latency bound.

### 4.3 Minimal regressions

Result directories:

```text
/home/bxcui/gem5/benchmarks/results/tcc_prepare_event_blocking_20261017
/home/bxcui/gem5/benchmarks/results/tcc_prepare_event_empty_20261017
```

Both strict blocking TCOMMIT and empty-then-nonempty tests pass.  Both report
zero H and FIFO-WCL violations.

## 5. Conclusion and next task

The owner-busy path is now event-driven and eliminates nearly all pre-token
polling checks in Genome/16 without changing commit/abort behavior.  The
remaining predictability gap is semantic rather than scheduling overhead:
`L_pre_admission` is measured but not statically bounded.

The next correctness task is a deterministic, phase-gated partial-line test
that places a competing write between `PREP_READY` and FIFO grant and checks
the complete final cache line.  The next timing task is to define whether
pre-admission preparation receives a finite architectural bound or remains an
explicit exclusion from the ready-to-finish WCL guarantee.

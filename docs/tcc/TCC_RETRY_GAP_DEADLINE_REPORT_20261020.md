# TCC retry-gap runtime deadline report

Date: 2026-10-20

## 1. Objective

The logical-response checker previously measured `G`, the interval from a
restartable abort to the next successful TSTART, only after the restart.  This
stage adds a runtime actuator for the configured backoff and an independent
watchdog for the complete interval.

This distinction matters because `G` contains two different components:

```text
G = scheduled retry backoff + CPU suspend/event/checkpoint-restart overhead.
```

Limiting the backoff alone does not prove that the complete gap is bounded.

## 2. Actual restart path

The implemented path is:

```text
TCCSequencer::tmAbort
  -> record restart-pending and arm G+1 watchdog
  -> pseudo_inst::scheduleTmConflictRestart
  -> consume restart-pending
  -> clamp requested backoff to G
  -> TmRestartEvent waits until the CPU context is suspended
  -> TCCSequencer::tmRestart / tmBegin
  -> startLogicalResponseAttempt retires the watchdog
  -> restore PC, integer registers, and user-visible misc checkpoint
  -> reactivate CPU context
```

The logical TSTART occurs in `tmRestart()` before the architectural checkpoint
is restored and the CPU is reactivated.  Consequently the measured `G` is the
abort-to-new-TSTART control interval; subsequent restored-instruction
execution belongs to the new attempt/recovery phase.

## 3. Implementation

New configuration:

- `--tcc-enforce-logical-retry-gap-deadline`;
- `--tcc-test-retry-gap-extra-delay-cycles` (verification only).

New behavior in `TCCSequencer`:

- `tmRestartBackoffCycles()` returns `min(requested_backoff, G)` and counts a
  clamp when the requested value was larger; if the watchdog already fired
  before restart scheduling, the remaining backoff is forced to zero;
- every restartable abort arms a generation-tagged watchdog at `G+1`;
- an on-time TSTART retires the watchdog and turns its later event stale;
- a late TSTART is caught either asynchronously by the event or synchronously
  at TSTART if both events occur on the same tick;
- state invariants require exactly one armed-or-missed deadline while a retry
  gap is open.

The watchdog deliberately does not pretend to force an already-delayed CPU
event backward in time.  A miss is recorded as evidence that the platform
failed the assumed `G` contract.

## 4. Reproduction

```sh
scons build/X86_TCC_OPT/gem5.opt -j4

RESULT_ROOT=results/tcc_retry_gap_deadline \
  bash util/tcc_experiments/run_tcc_retry_gap_deadline.sh
```

The workload is the two-core repeated-read conflict microbenchmark under Ruby,
`TimingSimpleCPU`, strict transaction boundaries, event-driven commit, FIFO
retry-bound enforcement, and `R=1`.

## 5. Results

| Case | Requested backoff | `G` | Test delay | Observed gap | Clamp | Deadline result | Program |
|---|---:|---:|---:|---:|---:|---|---|
| `on_time_no_clamp` | 1 | 4 | 0 | 1 | 0 | 1 met, 0 misses | PASS |
| `clamped_positive` | 64 | 4 | 0 | 4 | 1 | 1 met, 0 misses | PASS |
| `watchdog_negative` | 64 | 4 | 3 | 7 | 1 | 1 asynchronous miss | PASS |

All cases produced two final commits and exactly one conflict abort.  Each ran
for `3,136,000` gem5 ticks.  The negative control also produced exactly one
post-hoc retry-gap violation, proving agreement between the independent
deadline event and the existing interval oracle.

On-time runs recorded one stale watchdog event after TSTART retired the
generation.  This is expected and demonstrates that a scheduled watchdog
cannot accidentally affect a later transaction.

## 6. Regression

After the change:

- logical-response matrix: 6/6 PASS;
- recovery-phase timing matrix: 3/3 PASS;
- retry-abort-bound enforcement matrix: 3/3 PASS;
- new retry-gap deadline matrix: 3/3 PASS.

The `X86_TCC_OPT` binary compiled successfully.  Basic and Adaptive builds are
also rebuilt before commit to verify that the shared Sequencer interface is
valid for all three TCC protocol variants.

## 7. What is and is not proved

Proved for the tested model paths:

- requested software/model backoff is never larger than configured `G` when
  enforcement is enabled;
- the complete abort-to-TSTART interval has an independent live deadline
  monitor;
- on-time retirement, stale-event isolation, and late-event detection work;
- a detected timing failure does not corrupt functional rollback.

Not yet proved:

- that CPU suspension and checkpoint restart always complete within `G` for
  every workload and host-independent gem5 state;
- that the current event model is already a synthesizable RTL deadline
  controller;
- a finite universal bound for ordinary attempt time `A`.

## 8. Next step

Decompose `A` into bounded subintervals: transaction execution to terminal
request, terminal-control drain, and (where applicable) rollback/restart
control.  First add event timestamps and blocker attribution without changing
functional behavior; then choose the narrowest unbounded component for a
runtime deadline actuator.

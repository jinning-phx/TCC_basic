# Yada retry-gap phase report (2026-10-23)

## 1. Objective

The finite STAMP profile previously measured the interval from a restartable
abort to the next `TSTART` as one aggregate retry gap.  This stage decomposes
that interval so a large value can be attributed to an implementation
component rather than loosely described as application or scheduler delay.

## 2. Implemented phase model

For every automatic conflict/deadline restart, gem5 now records:

```text
abort
  -> restart scheduling       : dispatch
  -> first TmRestartEvent     : scheduled/backoff wakeup
  -> CPU safely suspended     : suspend drain
  -> successful tmRestart     : sequencer wait
  -> next TSTART
```

The original retry gap is unchanged.  The implementation additionally checks
the tick-level invariant:

```text
retry_gap = dispatch + scheduled + suspend + sequencer_wait
```

The start marker remains the restartable abort in
`TCCSequencer::recordLogicalResponseAbort()`.  `scheduleTmConflictRestart()`
records dispatch completion, and `TmRestartEvent::process()` records its first
event firing and CPU-safe suspension.  The existing `tmRestart()`/`tmBegin()`
path terminates the interval at the next `TSTART`.

Checkpoint restoration, decoder reset, and `ThreadContext::activate()` occur
in the same gem5 event after `tmRestart()`; they consume zero modeled cycles
in the current TimingSimpleCPU integration.  Instructions fetched after
activation belong to the next transaction's execution phase, not the retry
gap.  No guest pthread/barrier function lies on this automatic restart path.

## 3. New statistics

- `m_tcc_logical_retry_gap_dispatch_cycles`
- `m_tcc_max_logical_retry_gap_dispatch_cycles`
- `m_tcc_logical_retry_gap_scheduled_cycles`
- `m_tcc_max_logical_retry_gap_scheduled_cycles`
- `m_tcc_logical_retry_gap_suspend_cycles`
- `m_tcc_max_logical_retry_gap_suspend_cycles`
- `m_tcc_logical_retry_gap_sequencer_wait_cycles`
- `m_tcc_max_logical_retry_gap_sequencer_wait_cycles`
- `m_tcc_logical_retry_gap_phase_accounting_checks`
- `m_tcc_logical_retry_gap_phase_accounting_violations`

The predictable-profile validator requires the phase-check count to equal the
existing retry-gap-check count and treats every accounting violation as a
test failure.

## 4. Microbenchmark validation

Command:

```bash
RESULT_ROOT=<result-root> \
bash util/tcc_experiments/run_tcc_retry_gap_deadline.sh
```

The test covers an on-time restart, a clamped backoff, and an independent
watchdog negative control.  All three pass their original assertions and the
new phase-accounting assertions:

| case | total gap | dispatch | scheduled | suspend | sequencer | phase checks | violations |
|---|---:|---:|---:|---:|---:|---:|---:|
| on-time | 1 | 0 | 1 | 0 | 0 | 1 | 0 |
| clamped | 4 | 0 | 4 | 0 | 0 | 1 | 0 |
| watchdog negative | 7 | 0 | 7 | 0 | 0 | 1 | 0 |

This demonstrates that injected backoff/deadline delay is attributed to the
event-scheduling phase and that the new observers do not change deadline
behavior.

## 5. Yada experiment

Yada was run with the accepted full-STAMP profile at 4, 8, and 16 cores:

```bash
STAMP_ROOT=<patched-stamp-root-with-TCC_ORACLE> \
OUT_ROOT=<result-root> \
BENCHMARKS=yada CORES="4 8 16" \
bash util/tcc_experiments/stamp/run_stamp_full_finite_profile.sh
```

All three application oracles and all timing, accounting, capacity, and
deadline checks pass.

| cores | gaps | total gap cycles | max gap | dispatch total | scheduled total | suspend total | sequencer total | suspend share |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 4 | 23 | 11,208 | 8,583 | 0 | 274 | 10,934 | 0 | 97.6% |
| 8 | 30 | 60,218 | 15,706 | 0 | 461 | 59,757 | 0 | 99.2% |
| 16 | 60 | 160,000 | 16,183 | 0 | 932 | 159,068 | 0 | 99.4% |

Phase maxima are:

| cores | max dispatch | max scheduled | max suspend | max sequencer wait |
|---:|---:|---:|---:|---:|
| 4 | 0 | 19 | 8,564 | 0 |
| 8 | 0 | 23 | 15,695 | 0 |
| 16 | 0 | 23 | 16,171 | 0 |

For every core count, the retry-gap sample count equals the phase-accounting
sample count and the violation count is zero.

## 6. Conclusion

Under the accepted 512-line read-set and 256-line write-set profile, Yada's
current retry gap is not dominated by FIFO arbitration, Sequencer readiness,
pthread barriers, or programmed conflict backoff.  It is dominated by
TimingSimpleCPU safe suspension after an asynchronous conflict: the old-path
instruction or memory response must reach a restart-safe boundary before the
architectural checkpoint can be restored.

This is an implementation-level diagnosis, not yet a hardware WCET bound.
The next step is to subdivide the CPU suspend phase by CPU state (data-cache
response, instruction-cache response, translation, and ordinary running) and
then decide whether the model should bound those outstanding operations or
change the abort interface to provide an explicit bounded squash response.

## 7. Evidence

- microbenchmarks:
  `results/tcc_retry_gap_phases_final_20261023/`
- Yada 4/8/16:
  `results/stamp_yada_retry_gap_phases_20261023/`
- final-binary Yada 16-core regression:
  `results/stamp_yada_retry_gap_phases_final_p16_20261023/`

Each experiment directory retains its command, console log, gem5
configuration, statistics, simulator exit status, and application validation
status.

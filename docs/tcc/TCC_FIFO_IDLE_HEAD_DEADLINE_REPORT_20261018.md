# Strict-FIFO idle-head A runtime deadline

Date: 2026-10-18

## Objective

The existing FIFO end-to-end checker treated the idle-head admission-to-grant
term `A` as an externally supplied assumption and reported a violation only
after a request was granted.  This change adds an opt-in execution policy that
turns that particular assumption into a runtime deadline:

- start: a request enters an empty strict-FIFO commit queue;
- legal interval: grant latency is at most `A` cycles;
- first illegal edge: `A + 1` cycles after admission;
- action: cancel the still-private attempt, abort, restore the architectural
  checkpoint, and retry;
- non-goal: this does not yet enforce the backlogged release-to-next-grant
  term `G`.

The pre-existing observation-only checker remains independent so that a
deliberate negative control can still measure an `A` violation without changing
execution.

## Implementation

### Configuration

New user option:

```text
--tcc-enforce-idle-head-to-grant-deadline
```

It reuses:

```text
--tcc-bound-idle-head-to-grant-cycles=A
```

Construction fails unless the protocol uses the strict fair FIFO arbiter,
event-driven commit wakeup, and a non-zero `A`.

For deterministic verification, a second option makes the existing pre-token
delay apply to only the first transaction attempt on each sequencer:

```text
--tcc-test-pretoken-delay-once
```

### State-machine behavior

`TCCSequencer::tccRecordFifoEnqueue()` arms a deadline only for a true
idle-head admission.  Snapshot preparation, owner wakeups, and preparation
retries do not reset the timer.

Two paths enforce the same deadline:

1. an event scheduled for `admission + A + 1` aborts a request that is still
   the private FIFO head;
2. `TCCSequencer::tryAcquireCommitToken()` rechecks the deadline immediately
   before calling the RubySystem arbiter, closing the same-cycle event-ordering
   race.

The event captures transaction serial, deadline generation, and admission
tick.  Grant, same-tick FIFO demotion, cancellation, or abort invalidates the
generation.  Therefore an old event cannot abort a later transaction.

The deadline is retired before token ownership.  A callback is forbidden from
aborting after token grant, commit-data collection, or publication begins;
reaching such a state with a live deadline is a fatal invariant violation, not
a silently suppressed timeout.

Deadline expiry is a separate abort cause.  It preserves the architectural
checkpoint, transaction timestamp, and ordered-transaction metadata needed for
retry, but it does not increment conflict-abort, consecutive-conflict, or
conflict-backoff statistics.

### Statistics

The implementation records:

- `m_tcc_idle_head_deadline_arms`;
- `m_tcc_idle_head_deadline_met_grants`;
- `m_tcc_idle_head_deadline_demotions`;
- `m_tcc_idle_head_deadline_cancellations`;
- `m_tcc_idle_head_deadline_aborts`;
- event-versus-pre-grant abort counts;
- stale event count;
- maximum admission-to-deadline-abort latency.

`m_tm_deadline_aborts` also separates timing-policy aborts from data conflicts
and guest-requested aborts.  The global classification oracle is:

```text
all_aborts = conflict_aborts + deadline_aborts + explicit_or_restart_aborts
```

For a completed run with no live request, the classification invariant is:

```text
arms = met_grants + demotions + cancellations + deadline_aborts
```

## Verification

### Build

All three affected binaries compiled and linked successfully after regenerating
the TCCSequencer parameters:

- `build/X86_TCC/gem5.opt`;
- `build/X86_TCC_OPT/gem5.opt`;
- `build/X86_TCC_ADAPT/gem5.opt`.

A common 2-core transactional smoke workload then passed in Basic, FIFO, and
Adaptive modes.  Each mode completed 64 commits with zero aborts.

### Deadline activation and rollback

Reproducer:

```bash
bash util/tcc_experiments/run_tcc_fifo_idle_head_deadline.sh
```

Result root:

```text
results/tcc_fifo_idle_head_deadline_final
```

The test injects a 5000-cycle pre-token pause only into the first attempt and
sets `A=1000` cycles.  Results:

| Metric | Value |
|---|---:|
| Maximum expiry latency | 1001 cycles |
| Transaction begins | 2 |
| Successful commits | 1 |
| Total aborts | 1 |
| General deadline aborts | 1 |
| Conflict / explicit aborts | 0 / 0 |
| Deadline aborts | 1 |
| Event deadline aborts | 1 |
| Synchronous guard aborts | 0 |
| Deadline arms | 2 |
| On-time grants | 1 |
| Conflict backoff events / cycles | 0 / 0 |
| Final memory check | PASS |

This proves that the first illegal edge triggers a deadline-classified abort,
the event-driven CPU path restores the checkpoint and retries, and the retried
transaction commits with the correct final memory image.  Enabling non-zero
conflict-backoff parameters while observing zero conflict-backoff events also
shows that the timing policy does not pollute the data-conflict policy.

The same reproducer first runs a boundary case with `A=1`.  The observed grant
latency is exactly one cycle, two transactions commit with zero aborts, and two
retired timer events are later counted as stale.  Thus `latency == A` remains
legal while the expiry case fires at `A + 1`; a retired timer cannot affect a
later transaction.

### 4/8/16-core non-expiry regression

Reproducer:

```bash
bash util/tcc_experiments/run_tcc_fifo_e2e_bound.sh
```

Result root:

```text
results/tcc_fifo_e2e_bound_deadline_final
```

| Cores | Commits | Aborts | Deadline arms | Deadline aborts | Max A | Max end-to-end | Bound | Result |
|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 4 | 128 | 0 | 89 | 0 | 1 | 1489 | 15312 | PASS |
| 8 | 256 | 0 | 97 | 0 | 1 | 2913 | 30624 | PASS |
| 16 | 512 | 0 | 46 | 0 | 1 | 6687 | 75584 | PASS |

All three runs also reported:

- zero `H`, `G`, `A`, and end-to-end bound violations;
- FIFO enqueue/grant/cancel conservation PASS;
- deadline classification conservation PASS;
- full commit coverage PASS.

### Observation-only negative control

The original checker was run without enforcement:

```bash
bash util/tcc_experiments/run_tcc_fifo_e2e_negative_control.sh
```

Result root:

```text
results/tcc_fifo_e2e_negative_final
```

It still reports `max_A=5001`, `A_bound=1`, one `A` violation, zero end-to-end
violations (the verification-gated sample is excluded), and PASS.  This shows
that enabling the new policy is an explicit behavioral choice rather than a
hidden change to the checker.

## Conclusion and remaining boundary

The strict-FIFO initial idle-head term `A` is now both observable and optionally
enforceable.  The tests establish expiry, safe rollback/retry, correct abort
classification, final-state correctness, zero false expiry in the current
4/8/16-core matrix, and accounting conservation.

The timer-event expiry path is directly activated (`event=1`).  The synchronous
pre-grant guard is implemented to close same-tick ordering races, but its
dedicated activation remains a separate directed-test task; this report does
not treat `sync=0` as empirical proof of that branch.  The boundary reproducer
observes two stale callbacks after on-time grants, so generation-based
stale-event isolation is exercised directly.

This is not yet a complete hard end-to-end WCL guarantee.  In particular, a
request that becomes head after a predecessor releases is governed by the `G`
assumption.  The next implementation task is a separate runtime `G` deadline
starting at predecessor release, with the same pre-grant synchronous guard and
stale-event protection.

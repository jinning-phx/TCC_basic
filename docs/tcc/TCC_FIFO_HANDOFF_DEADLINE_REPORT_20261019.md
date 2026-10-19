# Strict-FIFO handoff G runtime deadline

Date: 2026-10-19

## 1. Result

The strict-FIFO commit path now optionally enforces the configured handoff
term `G` instead of only measuring it after a grant.  A handoff segment starts
when either:

1. a commit-token owner releases the token while the FIFO remains backlogged;
2. an ownerless FIFO head is cancelled and a successor becomes the new head.

The new head may be granted through cycle `G`.  If it is still waiting on the
first illegal edge `G + 1`, its still-private transaction is aborted, its CPU
checkpoint is restored, and the transaction is retried.  The implementation
therefore establishes the following per-segment policy:

```text
release/head-transfer -> next grant <= G
otherwise abort at G + 1 and retry
```

This is a behavioral deadline, not an observation-only warning.  It completes
the runtime enforcement of the current FIFO timing decomposition:

```text
WCL_fifo_e2e <= (N - 1) * (H + G) + A + H
```

where `H` is token-hold service, `G` is one backlogged handoff segment, and
`A` is an initially idle head's admission-to-grant term.

## 2. Configuration and integration

The user-facing switch is:

```text
--tcc-enforce-release-to-grant-deadline
--tcc-bound-release-to-grant-cycles=<G>
```

Construction rejects enforcement unless strict FIFO, event-driven commit
wakeup, and a non-zero `G` are all enabled.  All TCC sequencers in one
`RubySystem` must use identical enforcement, bound, and verification-delay
settings.

Configuration is wired through:

- `configs/ruby/TCC.py`;
- `src/mem/ruby/system/Sequencer.py`;
- `TCCSequencer` constructor parameters.

`RubySystem` owns the global epoch because token release, FIFO head, queue
mutation, and grant are global arbitration state.  `TCCSequencer` owns the
per-transaction deadline state, rollback action, trace, and statistics.

## 3. State-machine behavior

### 3.1 Epoch creation

`RubySystem::noteTCCFifoTokenRelease()` starts a token-release epoch when an
owner releases while the queue is non-empty.

`RubySystem::tccCancelCommit()` starts a head-transfer epoch when an ownerless
head is removed and another waiter remains.  This makes cancellation explicit
rather than silently restarting the old release timer.

The global epoch records:

- active/inactive;
- head context;
- start tick;
- token-release versus head-transfer origin;
- monotonically increasing generation.

The selected `TCCSequencer` mirrors the armed state and start tick.  Queue
validation requires an ownerless non-empty FIFO to be covered by exactly one
of the initial-admission `A` epoch or handoff `G` epoch, never both and never
neither.

### 3.2 Expiry and grant race closure

The asynchronous event is scheduled in the head CPU clock domain at:

```text
deadline_tick = start_tick + (G + 1) * head_clock_period
```

The event captures generation, head, and start tick.  If grant, cancellation,
or same-cycle FIFO reordering has changed any of them, the callback is counted
as stale and cannot affect a later transaction.

`RubySystem::tccAcquireCommit()` also invokes the same expiry test immediately
before removing the head and granting the token.  This synchronous guard
closes event-ordering races on the `G + 1` edge.

At an on-time grant, the sequencer first records and checks the handoff segment,
then the global epoch is retired.  Same-cycle insertion of a lower context ID
can replace the head, but it inherits the original epoch start rather than
receiving a fresh budget.

### 3.3 Rollback and retry

Only an ordinary transaction that is still in `m_commit_waiting` and has not
received the token is runtime-deadline eligible.  Expiry calls the existing
`tmAbort(... deadline=true)` path and schedules a CPU restart for asynchronous
expiry.  Thus register/PC/misc checkpoint restoration and speculative-write
discard use the already verified transaction rollback path.

Deadline aborts increment `m_tm_deadline_aborts`; they do not increment data
conflict aborts, consecutive-conflict history, or conflict-backoff events.

Overflow-serialized requests are still observation-only for `G`: they do not
have the ordinary TCOMMIT rollback context required by this policy.

## 4. Statistics and invariants

The main new counters are:

```text
m_tcc_fifo_handoff_bound_checks
m_tcc_fifo_handoff_bound_violations
m_tcc_max_checked_fifo_handoff_cycles
m_tcc_fifo_head_transfer_to_grant_cycles
m_tcc_fifo_max_head_transfer_to_grant_cycles
m_tcc_fifo_handoff_deadline_arms
m_tcc_fifo_handoff_deadline_met_grants
m_tcc_fifo_handoff_deadline_demotions
m_tcc_fifo_handoff_deadline_cancellations
m_tcc_fifo_handoff_deadline_aborts
m_tcc_fifo_handoff_deadline_event_aborts
m_tcc_fifo_handoff_deadline_synchronous_aborts
m_tcc_fifo_handoff_deadline_stale_events
m_tcc_fifo_handoff_deadline_head_transfer_arms
m_tcc_max_fifo_handoff_deadline_abort_cycles
```

For a completed run with no live request:

```text
G_arms = on_time_grants + demotions + cancellations + G_deadline_aborts
FIFO_enqueues = FIFO_grants + FIFO_cancellations
```

The end-to-end summarizer now checks both conservation equations and reports
runtime `G` arms, aborts, head transfers, checks, and violations separately
from the older `A` deadline fields.

## 5. Directed verification

Reproducer:

```bash
RESULT_ROOT=results/tcc_fifo_handoff_deadline_final2 \
bash util/tcc_experiments/run_tcc_fifo_handoff_deadline.sh
```

The verification-only options create a grant-not-before gate relative to the
handoff epoch.  They do not change production behavior when omitted:

```text
--tcc-test-release-to-grant-delay-cycles=<cycles>
--tcc-test-release-to-grant-delay-once
```

### 5.1 Legal boundary

Two cores run 64 total non-conflicting transactions.  The injected one-shot
delay is exactly `G=16` cycles.

| Metric | Result |
|---|---:|
| Successful commits | 64 |
| Total/deadline aborts | 0 / 0 |
| Maximum release-to-grant gap | 16 cycles |
| Verification-delay activations | 1 |
| Stale callbacks | 9 |
| Program final-state check | PASS |

This proves that `elapsed == G` is legal and that a retired timer cannot abort
a later transaction.

### 5.2 First illegal edge, rollback, and head transfer

Three cores make a successor deterministic when the delayed head expires.  A
one-shot delay of 18 cycles is injected with `G=16`.

| Metric | Result |
|---|---:|
| Transaction begins | 97 |
| Successful commits | 96 |
| Total/deadline aborts | 1 / 1 |
| Conflict/explicit aborts | 0 / 0 |
| Event/synchronous deadline aborts | 1 / 0 |
| Deadline abort edge | 17 cycles (`G + 1`) |
| Head-transfer epochs armed | 1 |
| Conflict-backoff events | 0 |
| Program final-state check | PASS |

The extra begin proves retry.  The 96 correct commits prove recovery.  The
single head-transfer epoch proves that the successor receives a new, explicit
handoff segment after cancellation.

## 6. 4/8/16-core end-to-end regression

Reproducer:

```bash
RESULT_ROOT=results/tcc_fifo_e2e_bound_g_deadline_final \
bash util/tcc_experiments/run_tcc_fifo_e2e_bound.sh
```

Workload: `tests/tm/tcc_arbiter_pthread_v25.c`.  Each thread commits 32
independent transactions, each updating 32 private cache lines.  Bounds use
collect/install/L1-ack/release/control assumptions `8/9/1/8/32`, with
`G=16`, `A=16`, and commit-prepare retry budget 1.

| Cores | Commits | Aborts | G segments checked | G deadline aborts | Max E2E / bound | Result |
|---:|---:|---:|---:|---:|---:|---|
| 4 | 128 | 0 | 39 | 0 | 1489 / 15312 | PASS |
| 8 | 256 | 0 | 159 | 0 | 2913 / 30624 | PASS |
| 16 | 512 | 0 | 466 | 0 | 6687 / 75584 | PASS |

Across all three runs:

- `G` deadline accounting conservation passed;
- FIFO enqueue/grant/cancel conservation passed;
- `H`, original release-to-grant `G`, generic handoff `G`, `A`, and E2E
  violations were all zero;
- all 896 successful commits were covered by the E2E oracle;
- no overflow, ordered, pre-admission, test-gate, abort, or head-transfer
  exclusion was used.

## 7. Negative control and regressions

Observation-only negative control, without runtime enforcement:

```bash
RESULT_ROOT=results/tcc_fifo_e2e_negative_control_g_final \
bash util/tcc_experiments/run_tcc_fifo_e2e_negative_control.sh
```

It deliberately observed `max_A=5001` against `A=1`, exactly one `A`
violation, and PASS for the expected negative-control oracle.  Therefore the
checker remains capable of detecting a violation and has not been hidden by
the new policy.

Existing regressions also passed:

- idle-head boundary: `A=1`, two commits, zero aborts;
- idle-head expiry: abort exactly at `A+1=1001`, retry and final commit;
- bounded prepare budget 1: one reprepare, no abort;
- bounded prepare budget 0: one deadline abort, retry and final commit.

All three binaries compiled and linked after the change:

```text
build/X86_TCC/gem5.opt
build/X86_TCC_OPT/gem5.opt
build/X86_TCC_ADAPT/gem5.opt
```

## 8. What is and is not proved

The evidence proves the implemented per-handoff contract: every eligible
release/head-transfer epoch either grants within `G` or aborts its current
head at `G+1`; rollback/retry preserves final state; normal 4/8/16-core runs do
not suffer false expiry.

It does not prove an unconditional finite release-to-eventual-successful-grant
latency if an unbounded number of successive heads can be cancelled.  Each
cancellation begins a new handoff segment.  E2E samples affected by such a
head transfer are therefore counted in
`m_tcc_fifo_e2e_bound_head_transfer_exclusions`, not silently claimed by the
original no-abort formula.  The current positive matrix has zero such
exclusions.

The asynchronous expiry branch is directly activated.  The synchronous
pre-grant guard is compiled and shares the same predicate, but a test with
`synchronous_aborts > 0` remains a separate event-priority directed test.

## 9. Next minimum task

The next predictability gap is not another timing counter.  It is a bounded
progress policy across repeated deadline/conflict aborts.  The minimum next
step is to define and verify a bounded-retry priority rule, then revise the
global WCL theorem to state how many handoff segments one transaction may
experience before it either commits or reaches an explicitly reported terminal
failure.  Until that rule exists, the defensible claim remains per-segment
`A/G/H` enforcement plus checked successful-commit latency under the listed
no-abort assumptions.

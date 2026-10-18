# Strict-FIFO End-to-End Commit-Latency Check

Date: 2026-10-18

## 1. Result

The strict-FIFO model now measures and checks a successful transaction from
its real FIFO admission until its terminal commit event.  This is separate
from the older ready-to-finish service metric.

Under the assumptions in Section 3, the implemented checker uses:

```text
WCL_fifo_e2e <= (N - 1) * (H + G) + A + H
```

The 4/8/16-core positive matrix completed 896 transactions with zero aborts.
All 896 successful commits were covered by the end-to-end checker, with zero
`H`, `G`, `A`, or end-to-end violations.  A 5000-cycle verification gate then
produced the required `A` violation, demonstrating that the checker is not a
pass-only counter.

This is a checked static-bound model under explicit assumptions.  It is not
an unconditional proof that arbitrary external traffic or repeated snapshot
invalidation has a finite bound.

## 2. Implementation

### Per-core admission lifetime

`src/mem/ruby/system/TCCSequencer.hh` and `.cc` add persistent FIFO-admission
state.  `TCCSequencer::tccRecordFifoEnqueue()` records the admission tick once;
grant and cancellation clear only active queue metadata.  The admission tick
survives until `finishCommitWait()` checks the terminal event, after which
`clearTransaction()` clears it.

This avoids substituting `PREP_READY` for the transaction boundary.  A checked
sample begins at the actual global FIFO insertion.

### Idle-head bound `A`

`RubySystem::tccRegisterCommitRequest()` marks an admission as an idle-head
case only when:

- the token has no owner;
- the request is inserted at the FIFO head; and
- no backlogged release-to-grant timer is active.

Same-cycle insertion remains ordered by `(enqueue tick, context id)`.  If a
lower context ID is inserted ahead, the displaced request loses its idle-head
marker in both global and local state.  `validateTCCCommitQueue()` permits at
most one valid idle-head marker, and only at the queue head.

`TCCSequencer::tccRecordFifoGrant()` measures admission-to-grant latency for
these requests and checks it against configured `A`.

### End-to-end check and exclusions

`TCCSequencer::finishCommitWait()` checks admission-to-terminal latency for a
successful, ordinary FIFO transaction.  It explicitly reports, rather than
silently accepting, these excluded cases:

- capacity overflow serialization;
- ordered transactions;
- a commit attempt that started before FIFO admission;
- the verification-only pre-token gate.

Post-admission aborts have a separate exclusion counter.  The experiment
oracle requires zero aborts so an aborted predecessor cannot silently weaken
the global interference assumptions.

### Configuration and statistics

New options in `configs/ruby/TCC.py` and `Sequencer.py`:

```text
--tcc-fifo-end-to-end-bound-check
--tcc-bound-idle-head-to-grant-cycles=<A>
```

Important new statistics are:

```text
m_tcc_fifo_idle_head_to_grant_samples
m_tcc_max_checked_idle_head_to_grant_cycles
m_tcc_idle_head_to_grant_bound_checks
m_tcc_idle_head_to_grant_bound_violations
m_tcc_configured_fifo_e2e_bound_cycles
m_tcc_fifo_e2e_bound_checks
m_tcc_fifo_e2e_bound_violations
m_tcc_max_checked_fifo_e2e_cycles
m_tcc_fifo_e2e_bound_*_exclusions
```

The older source/statistic name `P` denotes the same backlogged
release-to-next-grant quantity called `G` in this report.

## 3. Bound and assumptions

- `N`: number of registered TCC sequencers/cores;
- `H`: one transaction's maximum token-hold service time, computed from the
  configured write-set capacity and collect, publish, release, and control
  assumptions;
- `G`: maximum token release-to-next-grant gap while the FIFO remains
  backlogged; preparation of that next head is included;
- `A`: maximum idle-head admission-to-grant time, including the registered
  request sampling cycle and the head's snapshot preparation.

The formula assumes:

1. strict fair FIFO arbitration;
2. at most one outstanding transaction request per core;
3. event-driven commit wakeup;
4. no conflict-aware or retry-priority deferral before FIFO admission;
5. no overflow, ordered transaction, or verification gate in a checked
   successful sample;
6. no abort among the contenders used to establish the experiment claim;
7. configured `H`, `G`, and `A` are conservative for the admitted workload.

The `A` term already contains the registered one-cycle sampling boundary, so
the formula must not add another standalone `+1`.

## 4. Reproduction

Positive matrix:

```text
cd /home/bxcui/gem5/gem5_v25_tcc
RESULT_ROOT=/home/bxcui/gem5/benchmarks/results/\
tcc_fifo_e2e_bound_v25_20261018 \
CORES="4 8 16" RUN_TIMEOUT=5m \
bash util/tcc_experiments/run_tcc_fifo_e2e_bound.sh
```

Negative control:

```text
RESULT_ROOT=/home/bxcui/gem5/benchmarks/results/\
tcc_fifo_e2e_negative_v25_20261018 \
bash util/tcc_experiments/run_tcc_fifo_e2e_negative_control.sh
```

The positive runner uses `H` phase assumptions 8/9/1/8/32 cycles for
collect/install/L1-ack/release/control, `G=16`, and `A=16` cycles.

## 5. Positive matrix

Workload: `tests/tm/tcc_arbiter_pthread_v25.c`.  Every thread executes 32
non-conflicting transactions, each updating 32 private cache lines.  This
stresses simultaneous commit requests without mixing data-conflict rollback
into the arbitration bound.

| Cores | Commits | Aborts | Max ahead | max H / bound | max G / bound | max A / bound | max E2E / bound | E2E checks / violations |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | 128 | 0 | 3 | 826 / 3812 | 0 / 16 | 1 / 16 | 1489 / 15312 | 128 / 0 |
| 8 | 256 | 0 | 5 | 766 / 3812 | 0 / 16 | 1 / 16 | 2913 / 30624 | 256 / 0 |
| 16 | 512 | 0 | 9 | 1359 / 4708 | 0 / 16 | 1 / 16 | 6687 / 75584 | 512 / 0 |

Additional oracles:

- FIFO enqueue/grant/cancel was `128/128/0`, `256/256/0`, and `512/512/0`;
- idle-head `A` checks were 89, 97, and 46, all with zero violations;
- all overflow, ordered, pre-admission, gate, and abort exclusions were zero;
- formula recomputation exactly matched the configured bounds;
- application output, FIFO conservation, and commit coverage all passed;
- `simTicks` were 200382500, 267973500, and 403029500;
- host times were 1.58 s, 3.54 s, and 6.17 s.

The observed `G=0` is valid for this event-driven run: release and the next
grant occurred in the same simulated cycle.  The configured `G=16` remains a
conservative assumption rather than being replaced by the observed value.

## 6. Negative control

The partial-line reprepare test pauses an already-admitted, prepared idle head
for 5000 cycles.  It configures `A=1` intentionally.

| Oracle | Result |
| --- | ---: |
| application output | PASS |
| max measured A | 5001 cycles |
| configured A | 1 cycle |
| A checks / violations | 1 / 1 |
| verification-gate exclusions | 1 |
| end-to-end violations | 0 |

The application still commits the correct merged partial line.  The timing
checker reports the deliberately broken assumption, while the full sample is
explicitly excluded from the production end-to-end claim.

## 7. Build and regression

Final Basic, FIFO, and Adaptive binaries all built successfully.  The empty
transaction regression then passed on all three modes with two commits and
zero aborts per mode.  This confirms that the new checker remains opt-in and
does not route Basic or Adaptive through strict-FIFO checking.

The first positive invocation was rejected before simulation because the
runner omitted the required event-driven option.  The runner now supplies
that option.  The first negative-control build also used a normal libc link
for a test that defines its own `_start`; the final script uses the repository
Makefile and `libm5.a`.  Neither rejected attempt is included as experiment
data.

## 8. What this proves and what remains

The result proves that, for the tested no-conflict workload and stated
configuration:

- strict FIFO admission is conserved and starvation-free over the observed
  execution;
- the configured phase, token-hold, service-gap, idle-head, and end-to-end
  checks cover every successful transaction;
- the implemented detector catches a deliberately violated `A` assumption.

It does not prove that `A`, `G`, or every Ruby/network response is bounded for
arbitrary programs.  In particular, repeated external changes to a partial
line can cause repeated snapshot reconstruction.  The next highest-priority
real-time task is therefore to define and implement a bounded preparation
policy: either a finite reprepare budget followed by abort, or a protocol
rule that reserves/stabilizes the source data.  Only then can `A` be derived
from architectural constants instead of supplied as an experimentally
checked assumption.

Follow-up: the finite retry-budget alternative was subsequently implemented
and verified in `TCC_BOUNDED_COMMIT_PREPARE_REPORT_20261018.md`.  This closes
the unbounded retry-count gap.  The absolute duration of one preparation
attempt and the configured `A` bound remain timing assumptions that must be
enforced or derived separately.

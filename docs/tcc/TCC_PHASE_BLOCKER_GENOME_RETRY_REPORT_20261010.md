# TCC phase/blocker tracking, commit wakeup fix, and Genome retry priority

Date: 2026-10-10
Branch: `tcc-v25-migration`

## 1. Scope

This work adds measured transaction phases and blocker attribution to the
Ruby/TCC path, implements an opt-in bounded retry-priority policy, and uses the
new evidence to find a lost-wakeup defect in commit publication.  All policy
controls default to disabled; the wakeup repair applies to every policy because
it closes a functional event path rather than changing arbitration semantics.

## 2. New timing and blocker evidence

Each `TCCSequencer` now records:

- execution: `TSTART` to the first `TCOMMIT` attempt or abort;
- token arbitration: first token request to grant/cancel;
- commit-packet serialization;
- collect, publish, and release acknowledgement phases;
- total and maximum lifetime of aborted transaction attempts;
- the core and transaction serial responsible for the longest token-blocking
  interval;
- the protected retry core and transaction responsible for the longest
  retry-priority interval.

The timing groups expose totals, maxima, transaction/sample counts, and
histograms.  `TCC_BLOCKER` debug records provide the dynamic relation:

```text
waiter core/transaction -> stage -> blocker core/transaction
```

`extract_tcc_layered_stats.py` aggregates the per-core statistics and preserves
the owner fields from the same sequencer that reported the maximum interval.

## 3. Bounded retry-priority rule

The new `--tcc-retry-priority-exclusive` mode is valid only together with
`--tcc-retry-priority-deferral`.  An active retry becomes protected after the
configured number of consecutive conflict aborts.  While it has not passed its
previous conflict progress point plus the configured instruction margin,
remote writers with lower priority defer their commit attempt.

Priority is deterministic:

1. more consecutive conflict aborts;
2. earlier begin tick;
3. lower core ID.

The configured `--tcc-retry-priority-max-cycles` is a cumulative budget for
one competing transaction.  All separate deferral intervals and blocker
changes consume the same budget.  A deadline event wakes an event-driven
commit exactly when the remaining budget expires.  After exhaustion, that
transaction no longer defers for retry priority.  This bounds added
retry-priority interference, but does **not** by itself prove a finite
end-to-end transaction WCL when the number of abort/retry attempts is unbounded.

## 4. Verification

### 4.1 Commit data-source lost wakeup

An eight-core Genome trace exposed a transaction that owned the global commit
token but could not obtain one commit line from its local data source.
`buildCommitLine()` returned false and incremented
`m_tcc_commit_data_source_waits`, but no later event retried publication.  The
token therefore remained owned indefinitely and every other requester waited.

`scheduleCommitDataSourceRetry()` now schedules one retry on the next Ruby
cycle.  The callback is guarded by the transaction serial, clears its pending
flag, and invokes `tccNotifyCommitReady()`.  Transaction begin and cleanup reset
the retry state.  This preserves token ownership while making a transient data
source stall event-driven and recoverable.

### 4.2 Build and model checks

Build:

```text
env PYTHON_CONFIG=/home/bxcui/miniconda3/bin/python3-config \
  scons --ignore-style build/X86_TCC/gem5.opt -j8
```

Results:

- C++ build: PASS;
- Python verification unit tests: 26/26 PASS;
- finite Basic model: 52 states, 70 transitions, PASS;
- phase model: Basic/FIFO/Timestamp PASS;
- randomized two-core linearization, policy disabled: PASS;
- randomized two-core linearization, policy enabled with a 256-cycle budget:
  PASS; observed maximum retry-priority interval = 256 cycles;
- new phase statistics are present and `TCC_BLOCKER` records identify actual
  blocking core/transaction pairs.

## 5. Genome input selection

After the wakeup fix, the original `-g32 -s8 -n32` input completes at eight
cores under Basic, strong backoff, and bounded retry priority, but all three
produce the same `Sequence matches gene: no` result.  Because the mismatch is
policy independent, that input is not used to compare arbitration policies.

The controlled scaling experiment therefore uses `-g64 -s8 -n64`, the smallest
tested input that produces `Sequence matches gene: yes` through eight cores.
At sixteen cores, strong backoff and bounded retry also pass.  This input choice
is recorded by the reproduction script and its metadata file.

## 6. Genome 2/4/8/16-core experiment

Reproduction command:

```text
RESULT_ROOT=$PWD/results/tcc_genome_g64_retry_priority_scaling_20261010 \
RUN_TIMEOUT=600s \
ABS_MAX_TICK=10000000000 \
bash util/tcc_experiments/run_stamp_genome_retry_priority.sh
```

Common configuration: gem5 25.1.0.1, Ruby/TCC, TimingSimpleCPU, strict commit
boundary, Genome `-g64 -s8 -n64`, and a 10,000,000,000-tick ceiling.  `small`
uses backoff 8/512/skew 7; `strong` uses 64/65536/skew 127; `bounded` keeps the
small settings and adds a 65,536-cycle exclusive retry budget after one abort
with a 64-instruction progress margin.

| Cores | Policy | Result | simTicks | Commits | Aborts | Abort rate | Max consecutive aborts | Priority tx | Priority cycles | Max priority interval |
|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 2 | small | PASS | 1,133,699,000 | 384 | 7 | 1.79% | 2 | 0 | 0 | 0 |
| 2 | strong | PASS | 1,134,421,000 | 384 | 8 | 2.04% | 2 | 0 | 0 | 0 |
| 2 | bounded | PASS | 1,135,074,000 | 384 | 10 | 2.54% | 1 | 1 | 2,842 | 2,842 |
| 4 | small | PASS | 1,144,394,000 | 385 | 24 | 5.87% | 4 | 0 | 0 | 0 |
| 4 | strong | PASS | 1,146,101,000 | 385 | 24 | 5.87% | 4 | 0 | 0 | 0 |
| 4 | bounded | PASS | 1,156,794,000 | 385 | 25 | 6.10% | 3 | 19 | 63,785 | 15,982 |
| 8 | small | PASS | 1,211,941,000 | 384 | 60 | 13.51% | 7 | 0 | 0 | 0 |
| 8 | strong | PASS | 1,204,590,000 | 384 | 49 | 11.32% | 5 | 0 | 0 | 0 |
| 8 | bounded | PASS | 1,219,056,500 | 384 | 58 | 13.12% | 5 | 63 | 99,699 | 18,155 |
| 16 | small | MAX_TICK | 10,000,000,000 | 313 | 71 | 18.49% | 5 | 0 | 0 | 0 |
| 16 | strong | PASS | 1,352,834,500 | 393 | 96 | 19.63% | 8 | 0 | 0 | 0 |
| 16 | bounded | PASS | 1,360,396,000 | 392 | 104 | 20.97% | 6 | 202 | 366,513 | 37,763 |

Eleven of twelve points pass output validation.  The largest measured protected
interval is 37,763 cycles, below the configured 65,536-cycle budget.  Strong
backoff is 0.61% faster than small backoff at eight cores.  At sixteen cores,
bounded priority completes but is 0.56% slower than strong backoff; it is a
liveness/progress safeguard, not a demonstrated throughput optimization.

## 7. Interpretation and remaining limitation

The data establishes four narrow results: the transient commit-data wait now
wakes correctly; the protected interval obeys its configured bound in every
completed run; the policy preserves the validated Genome output; and it avoids
the sixteen-core small-backoff trajectory that reaches the simulation limit.

It does **not** prove universal starvation freedom, a finite whole-transaction
WCL, or a performance improvement.  A trace of the sixteen-core small case
shows one remaining transaction continuing load execution rather than waiting
for the commit token; enabling eager conflict abort does not remove that
trajectory.  The next work item is to attribute this long transaction to a
specific Genome phase/address pattern, then decide whether it is an application
schedule artifact or an unbounded retry/execution path that requires another
hardware progress rule.

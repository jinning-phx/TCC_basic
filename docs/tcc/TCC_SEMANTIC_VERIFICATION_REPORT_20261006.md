# TCC Semantic Verification Report: Release-Barrier Linearization

Date: 2026-10-06  
Branch: `tcc-v25-migration`  
Audited baseline: `c190f9d`  
Linearization implementation: `a5a6664`

## 1. Purpose

The earlier concrete-history checker treated `COMMIT_END` as the abstract
commit point. That event is emitted only after every release acknowledgement,
whereas a blocked request can resume after its line receives `TCC_RELEASE` and
before the committer receives every release acknowledgement. Therefore
`COMMIT_END` was a safe completion marker but not the exact visibility point.

This change makes the release barrier explicit and tests the concrete history
against the same transaction-level order used by the implementation.

## 2. Implemented change

`TCCSequencer::tmCommit` now emits:

```text
COMMIT_LINEARIZE(core, tx, order)
```

immediately after all publish/install acknowledgements have arrived and
immediately before any release message is injected. At this point:

- every line in the transaction write set has been installed;
- affected L1 controllers have acknowledged publication/invalidation;
- no stalled request has yet been released by this transaction;
- the global commit token is still owned by this transaction.

The trace projector preserves the new event and requires its count, as well as
the later `COMMIT_END` count, to equal gem5's `m_tm_commits` statistic. The
independent checker now:

- updates abstract committed memory at `COMMIT_LINEARIZE`;
- requires strictly increasing global commit-order numbers;
- rejects `COMMIT_END` before linearization;
- rejects abort after linearization;
- permits another transaction to observe the new value after linearization but
  before the original transaction's `COMMIT_END`.

## 3. Verification commands and results

### 3.1 Python checker tests

```bash
cd util/tcc_verify
python3 -m unittest \
  test_project_gem5_tcc_trace.py \
  test_check_tcc_trace.py
```

Result: **PASS**, 15 tests.

### 3.2 Independent finite model

```bash
python3 util/tcc_verify/model_check_basic_tcc.py
```

Result: **PASS**, 52 reachable states, 70 transitions, 4 terminal states,
`max_aborts=1`. This result remains a bounded two-core, one-address proof; it is
not an unbounded proof of the C++/SLICC implementation.

### 3.3 gem5 builds

```bash
scons build/X86_TCC/gem5.opt -j16
scons build/X86_TCC_OPT/gem5.opt -j16
```

Result: **PASS** for both configurations. Optional host dependencies reported
warnings only; the modified `TCCSequencer.cc` compiled and both binaries linked.

### 3.4 Concrete randomized histories

Basic TCC, two reproducible seeds:

```bash
ITERATIONS=16 SEEDS='1 7' \
RESULT_ROOT=/tmp/tcc_linearize_verify RUN_TIMEOUT=120s \
util/tcc_verify/run_randomized_verification.sh
```

| Seed | Program | Projection | Semantic checker | Commits | Aborts | Events | simTicks |
|---:|---|---|---|---:|---:|---:|---:|
| 1 | PASS | PASS | PASS | 32 | 7 | 149 | 16,147,500 |
| 7 | PASS | PASS | PASS | 32 | 9 | 155 | 16,220,000 |

Three arbitration modes, one short reproducible seed:

```bash
ITERATIONS=16 SEEDS='1' \
RESULT_ROOT=/tmp/tcc_linearize_arbiter RUN_TIMEOUT=120s \
util/tcc_verify/run_randomized_arbiter_matrix.sh
```

| Mode | Program | Projection | Semantic checker | Commits | Aborts | Events | simTicks |
|---|---|---|---|---:|---:|---:|---:|
| Basic | PASS | PASS | PASS | 32 | 7 | 149 | 16,147,500 |
| FIFO | PASS | PASS | PASS | 32 | 7 | 149 | 16,147,500 |
| Timestamp | PASS | PASS | PASS | 32 | 7 | 149 | 15,505,500 |

The mode table is semantic evidence only. Sixteen iterations and one seed are
not sufficient for a performance conclusion.

## 4. What this closes

- The concrete trace no longer approximates visibility with `COMMIT_END`.
- Observed Basic, FIFO, and Timestamp histories use the same exact abstract
  linearization event.
- The checker distinguishes transaction visibility from later protocol
  completion.
- The trace/statistics cross-check detects a missing linearization or terminal
  event.

## 5. What remains open

- An exhaustive two-line model with explicit collect, publish/install, release,
  stalls, and all relevant interleavings.
- Explicit concrete trace events for phase requests and acknowledgements, with
  phase-count/statistics cross-checks.
- Scheduler-inclusive bounded exploration for Basic, FIFO, and Timestamp.
- Closure of reachable-but-uncovered L1 transitions.
- Replacement, capacity-overflow, exception, interrupt, syscall, I/O, DMA, and
  non-`TimingSimpleCPU` policies outside the current claim.

Follow-up completed: `ac68149` adds the phase-aware two-line reference model and
`9c89cf9` adds concrete per-line phase/ACK projection. The next semantic task is
closing reachable-but-uncovered L1 transitions, not a large performance
experiment.

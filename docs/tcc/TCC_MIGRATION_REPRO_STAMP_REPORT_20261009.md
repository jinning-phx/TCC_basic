# TCC migration, reproduction, and STAMP validation report (2026-10-09)

## 1. Outcome

This stage closes the classified strict-profile transition target, packages the
Basic-TCC conformance checks behind one command, and ports all eight STAMP
applications. It also fixes two correctness/liveness defects found by STAMP:
Directory TBE allocation was not guarded, and a conflicted transaction could
continue far enough to observe mixed committed versions before its delayed
abort. The default profile now restarts on a remote read-set conflict.

The latest Basic conformance bundle passes all eight stages. Under the current
default correctness profile, six of eight STAMP applications pass a bounded
two-core output-oracle run. Genome and Intruder make progress but do not finish
within the bounded timeout; they remain open and are not counted as passes.

## 2. Code changes and reasons

### 2.1 Transition classification

`IW + OwnCommit -> IW` is retained for the historical polling/debug profile but
is redundant under strict blocking TCOMMIT: a local store miss must complete
before commit begins. The strict classified target is therefore:

- L1: 28/28 classified reachable transitions observed; 5 redundant and 30
  defensive/unproven handlers retained;
- Directory: 21/21 classified reachable transitions observed;
- classification errors: 0.

### 2.2 Directory TBE resource checking

`TCC-dir.sm` now invokes `check_allocate(TBEs)` before allocating read, write,
or commit TBEs. This makes resource pressure enter Ruby's normal stall/wakeup
path instead of reaching an allocation assertion.

### 2.3 Opacity-safe conflict handling

STAMP Bayes exposed a mixed-version execution in the former delayed-abort mode:
a transaction read a shared list, received a conflicting remote commit, then
continued and reread the invalidated line before reaching TCOMMIT. That behavior
is not opacity-safe. Eager remote-conflict restart is now the default; the old
deferred mode is explicitly a diagnostic switch outside the correctness claim.

The new `tcc_repeat_read_conflict` test forces read -> remote commit -> reread.
It passes only when the reader restarts before observing both versions in one
attempt. The reproduced run records 2 commits, 1 abort, and final value 15.

### 2.4 Strict-boundary wakeup repair

Eager restart exposed a stale-suspend path when a thread was already suspended
waiting for strict TCOMMIT. `scheduleTmConflictRestart` now recognizes the
existing suspended state rather than creating another pending suspend. The
seed-29 regression completes in polling and strict modes; the strict run records
8 commits, 1 abort, 9 suspends, 32 wakeups, and 4,968,500 ticks.

## 3. One-command Basic conformance reproduction

Command:

```bash
cd /home/bxcui/gem5/gem5_v25_tcc
BUILD=0 REPETITIONS=1 ITERATIONS=8 SEEDS='11 29' RUN_TIMEOUT=120s \
  RESULT_ROOT=$PWD/results/tcc_basic_repro_eager_suspendfix_20261009 \
  util/tcc_verify/run_basic_conformance_repro.sh
```

Every stage passed:

| Stage | Result |
|---|---|
| unit tests | PASS |
| Basic finite-state model | PASS |
| phased Basic model | PASS |
| strict randomized traces | PASS |
| 13 minimal semantic tests | PASS |
| directed protocol transitions | PASS |
| 129-line capacity path | PASS |
| classified transition coverage | PASS |

The bundle contains exact commands, Git state, binary/configuration hashes,
logs, raw gem5 output, summaries, the tracked diff, and SHA-256 checksums:

`results/tcc_basic_repro_eager_suspendfix_20261009`

## 4. STAMP port and bounded validation

All eight applications build from the tracked patch and preparation script:
Bayes, Genome, Intruder, Kmeans, Labyrinth, SSCA2, Vacation, and Yada. The run
script fixes Basic arbitration, strict TCOMMIT, default eager conflict restart,
and deterministic retry backoff (base 8, maximum 512, core skew 7 cycles).

| Application | Scope | Status | Commits | Aborts | Abort rate | Max commit wait |
|---|---:|---|---:|---:|---:|---:|
| Bayes | 2 cores | PASS | 115 | 25 | 17.8571% | 130,842 cycles |
| Kmeans | 2 cores | PASS | 135 | 7 | 4.9296% | 223 cycles |
| Labyrinth | 2 cores | PASS | 12 | 3 | 20.0000% | 569 cycles |
| SSCA2 | 2 cores | PASS | 47,259 | 9 | 0.0190% | 226 cycles |
| Vacation | 2 cores | PASS | 256 | 0 | 0% | 444 cycles |
| Yada | 2 cores | PASS* | 51 | 1 | 1.9231% | 2,563 cycles |
| Genome | 1 core | PASS | 232 | 0 | 0% | 314 cycles |
| Genome | 2 cores | TIMEOUT | — | — | — | — |
| Intruder | 2 cores | TIMEOUT | — | — | — | — |

`PASS*` for Yada is a completion oracle only because upstream disables its
independent `mesh_check`. The Genome and Intruder traces show transaction
progress, so the present evidence is a bounded performance/liveness timeout,
not a proven deadlock and not a correctness pass. A smaller Bayes four-core case
also passes with 33 commits and 4 aborts.

Primary result directories:

- `results/stamp_all_default_eager_p2_20261009`;
- `results/stamp_labyrinth_fixed_input_p2_20261009`;
- `results/stamp_ssca2_default_eager_p2_20261009`;
- `results/stamp_genome_tiny_p1_20261009`;
- `results/stamp_bayes_p4_default_fixed_tiny_20261009`.

## 5. What is and is not proved

The evidence supports a bounded claim: for TimingSimpleCPU SE mode, the tested
Basic-TCC implementation follows the declared transaction/phase contract on the
classified strict-profile paths, and six real STAMP applications complete with
their available output oracle at two cores.

It does not prove unbounded equivalence to every execution allowed by the 2004
papers, correctness for exceptions/I/O/DMA/nesting or other CPU models, formal
unreachability of retained defensive transitions, a full all-application
2/4/8/16 matrix, or a formal worst-case latency bound.

## 6. Next priority

1. Instrument the last completed transaction and phase residence in Genome and
   Intruder, then distinguish algorithmic workload, repeated abort, commit-token
   starvation, or network/phase wait.
2. Once both complete at two cores, freeze the code commit and run the full
   2/4/8/16 Basic matrix with identical parameters and timeouts.
3. Only after the correctness matrix is frozen, compare FIFO/Timestamp timing
   and derive observed latency distributions separately from formal WCL bounds.

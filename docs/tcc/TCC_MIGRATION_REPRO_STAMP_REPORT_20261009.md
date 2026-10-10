# TCC migration, reproduction, and STAMP validation report (updated 2026-10-10)

## 1. Outcome

This stage closes the classified strict-profile transition target, packages the
Basic-TCC conformance checks behind one command, and ports all eight STAMP
applications. It also fixes two correctness/liveness defects found by STAMP:
Directory TBE allocation was not guarded, and a conflicted transaction could
continue far enough to observe mixed committed versions before its delayed
abort. The default profile now restarts on a remote read-set conflict.

The latest Basic conformance bundle passes all eight stages. Under the current
default correctness profile, all eight STAMP applications pass a bounded
two-core output-oracle run. This is a correctness/compatibility matrix using
deliberately small inputs, not a reference-input performance claim.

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

### 2.5 STAMP backend-classification repair

Genome used `#if defined(HTM) || defined(STM)` at three sites to enable
per-thread work partitioning. The TCC adapter originally defined only
`GEM5_TCC`, so every thread processed the full bucket range and eventually spun
inside a transaction after `constructEntries` filled. The adapter patch now
includes `GEM5_TCC` at all three parallel-partition sites. The same source tree
then completes at two cores with a correct reconstructed sequence.

### 2.6 STAMP simulation-exit boundary

At eight cores, Vacation and Yada completed their application checks and printed
correct results, but gem5 later faulted while the STAMP pthread pool was being
destroyed. The GEM5_TCC adapter now flushes output and invokes `m5_exit(0)` from
`TM_SHUTDOWN`, which is reached after each application's oracle. A fresh archive
still patches and builds all eight applications. Vacation and Yada now pass at
eight cores with 256/4 and 81/27 commits/aborts respectively. This validates the
application-through-oracle interval; it does not validate post-oracle allocator
or pthread teardown.

### 2.7 Input-layout control

The original runner prepared Kmeans/Labyrinth/Yada inputs below `OUT_ROOT` and
passed the resulting absolute path to the guest. Two byte-identical `color100`
files (identical SHA-256) produced materially different Kmeans eight-core
progress solely because the path in `argv` changed. The runner now launches
gem5 from `GEM5_ROOT`, stores prepared inputs under the fixed
`results/stamp_inputs` directory, and passes repository-relative names. A
Basic run repeated under two different output directories then produced the
same 3-billion-tick snapshot: 135 commits and 129 aborts.

With that fixed layout, the same Kmeans window yields 112 commits/47 aborts for
FIFO and only 13/13 for Timestamp. Timestamp records 19 ordering waits: an old
still-executing transaction blocks younger commit-ready transactions. This is
direct evidence that the current strict start-timestamp policy can create
head-of-line blocking and cannot yet be claimed as a predictability improvement.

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
| Genome | 2 cores | PASS | 233 | 5 | 2.1008% | 323 cycles |
| Intruder | 2 cores | PASS | 122 | 6 | 4.6875% | 307 cycles |
| Kmeans | 2 cores | PASS | 135 | 7 | 4.9296% | 223 cycles |
| Labyrinth | 2 cores | PASS | 12 | 3 | 20.0000% | 569 cycles |
| SSCA2 | 2 cores | PASS | 47,259 | 9 | 0.0190% | 226 cycles |
| Vacation | 2 cores | PASS | 256 | 0 | 0% | 444 cycles |
| Yada | 2 cores | PASS* | 51 | 1 | 1.9231% | 2,563 cycles |

`PASS*` for Yada is a completion oracle only because upstream disables its
independent `mesh_check`. Genome prints `Sequence matches gene: yes`. Intruder
uses 16 flows and a 50% attack rate with seed 1; it generates 10 attacks and
finds all 10. A smaller Bayes four-core case also passes with 33 commits and 4
aborts.

Primary result directories:

- `results/stamp_all_default_eager_p2_20261009`;
- `results/stamp_labyrinth_fixed_input_p2_20261009`;
- `results/stamp_ssca2_default_eager_p2_20261009`;
- `results/stamp_genome_partition_fix_p2_20261010`;
- `results/stamp_intruder_a50_n16_p2_20261010`;
- `results/stamp_genome_intruder_clean_patch_p2_20261010` (fresh ZIP reproduction);
- `results/stamp_bayes_p4_default_fixed_tiny_20261009`.

## 5. What is and is not proved

The evidence supports a bounded claim: for TimingSimpleCPU SE mode, the tested
Basic-TCC implementation follows the declared transaction/phase contract on the
classified strict-profile paths, and all eight STAMP applications complete with
their available bounded output oracle at two cores.

It does not prove unbounded equivalence to every execution allowed by the 2004
papers, correctness for exceptions/I/O/DMA/nesting or other CPU models, formal
unreachability of retained defensive transitions, a full all-application
2/4/8/16 matrix, reference-input performance, or a formal worst-case latency
bound.

Scale-out testing also exposes remaining limitations. At four cores, seven of
eight applications pass and Bayes times out. At eight cores, Labyrinth,
Vacation, and Yada pass; Genome/Intruder fail before a valid clean exit and
Kmeans/SSCA2 time out. A current Genome 16-core rerun also times out. These are
open progress or high-core integration failures, not evidence of incorrect
zero-commit executions: timed-out simulations do not emit final statistics.
Selected 16-core bounded points do pass: Labyrinth records 40 commits/50
aborts, Vacation 256/12, and Yada 97/66.

## 6. Next priority

1. Freeze the adapter and reproduce the current pass/fail matrix at least three
   times, because Genome demonstrates run-to-run progress sensitivity.
2. Diagnose Basic-TCC high-core progress using per-phase wait, conflict-retry,
   and transaction-age statistics; keep application-oracle failures separate
   from host-timeout failures.
3. After the correctness/progress boundary is stable, compare FIFO/Timestamp
   timing and derive observed latency distributions separately from formal WCL
   bounds.

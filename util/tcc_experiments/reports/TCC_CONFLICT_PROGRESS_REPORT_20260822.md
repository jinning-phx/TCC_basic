# TCC conflict-progress measurement report

## Purpose

The commit-ready deferral experiment showed that Water-Nsquared had no
conflicting reader already waiting at commit.  This stage therefore measured
where conflicts occur in a transaction and how expensive the resulting retry
chains are before selecting another arbitration policy.

The instrumentation is observational.  It does not change conflict detection,
abort, rollback, backoff, arbitration, commit publication, or modeled delay.

## Measurement semantics

For each sequencer, the implementation records:

- cycles and retired instructions from transaction begin to the first conflict;
- cycles and retired instructions from that conflict through the eventual
  successful retry commit;
- cycles and retired instructions in the final successful retry attempt;
- additional conflict aborts in the same retry chain;
- an estimated remaining distance and instruction progress percentage, pairing
  the first failed attempt with its final successful retry.

The last item is a proxy rather than a counterfactual measurement.  Eager
abort prevents the failed attempt from naturally reaching commit, so the
successful retry length is used as an estimate of its full length.  The code
counts proxy clamps when the failed attempt's observed age exceeds the final
retry length.

`analyze_tcc_conflict_progress.py` aggregates per-sequencer means exactly.
Reported percentiles are approximate because they are reconstructed from gem5
histogram bucket midpoints, not raw event samples.

## Implementation evidence

- Transaction begin records `m_begin_tick` and `m_begin_instruction`.
- `recordConflictProgress` records only the first conflict in an attempt and
  preserves the first sample across retries.
- `recordCommitProgress` closes the retry chain at the first successful commit.
- Repeated conflict aborts increment a separate counter instead of creating a
  second chain.
- An explicit abort closes a pending chain as censored.
- The CPU instruction count comes from the sequencer's matching
  `ThreadContext::getCurrentInstCount()`.

Files:

- `src/mem/ruby/system/TCCSequencer.hh`
- `src/mem/ruby/system/TCCSequencer.cc`
- `util/tcc_experiments/analyze_tcc_conflict_progress.py`

The final sources passed `git diff --check`, Python syntax validation, and a
full `build/X86_TCC/gem5.opt` build on gem5 25.1.0.1.

## Targeted microbenchmark

Command configuration:

- `tcc_commit_ready_conflict_v25`;
- 2 `TimingSimpleCPU` cores;
- independent TCC Ruby;
- eager conflict abort;
- conflict backoff 256/2048 cycles with 15-cycle core skew.

The test passed with `3,038,500 simTicks`, 2 commits, and 1 conflict abort.  It
produced exactly one first-conflict sample, one recovered sample, no repeated
abort, and no censored sample.  This proves that one abort/restart/commit chain
is counted once.

The test deliberately spins before the first conflict but does not repeat that
spin after restart.  Its successful retry is therefore shorter than the failed
attempt and correctly triggers a proxy clamp.  This demonstrates the stated
limitation rather than a model failure.

Result directory:

- `/home/bxcui/gem5/benchmarks/results/tcc_conflict_progress_paired_micro_20260822`.

## Water-Nsquared experiment

Configuration:

- SPLASH-3 Water-Nsquared;
- 64 molecules, 3 timesteps, 16 cores;
- `TimingSimpleCPU`;
- independent TCC Ruby;
- eager conflict abort;
- conflict backoff 256/2048 cycles with 15-cycle core skew;
- commit overhead 1 cycle and 64 commit bytes/cycle;
- commit-ready deferral disabled.

Functional and top-level performance results:

| Result | Value |
|---|---:|
| PASS | 1 |
| XTT | 10.0248 |
| simTicks | 7,046,541,000 |
| simInsts | 17,458,214 |
| commits | 2,560 |
| conflict aborts | 129 |
| commit retries | 43 |
| commit wait cycles | 20,824 |

These values exactly match the previous Water 64/16 Basic run.  The
instrumentation therefore did not perturb modeled execution.

Conflict-chain accounting:

| Counter | Value |
|---|---:|
| first-conflict/recovered chains | 63 |
| additional aborts inside those chains | 66 |
| total conflict aborts | 129 |
| censored chains | 0 |

`63 + 66 = 129`, so every conflict abort is accounted for and all 63 chains
eventually committed.

Progress distribution:

| Metric | Mean | Approx. P50 | Approx. P90 | Approx. P95 |
|---|---:|---:|---:|---:|
| first-conflict age, cycles | 196.35 | 151.5 | 335.5 | 367.5 |
| first-conflict age, instructions | 1.81 | 1 | 2 | 3 |
| final successful retry, cycles | 191.21 | 135.5 | 311.5 | 543.5 |
| final successful retry, instructions | 10.08 | 6 | 7 | 16 |
| estimated remaining cycles | 50.05 | 7.5 | 139.5 | 367.5 |
| estimated remaining instructions | 8.27 | 5 | 5.5 | 13 |
| estimated instruction progress | 17.89% | 16.5% | 28.5% | 28.5% |
| conflict-to-success recovery cycles | 1,725.38 | 1,087.5 | 4,863.5 | 6,911.5 |

Thirty-one of 63 samples required at least one proxy clamp.  The progress
histograms show no 100% instruction sample and no zero remaining-instruction
sample, so these clamps arise from cycle length, not instruction length.
Cycle time varies between a failed attempt and a warm-cache/scheduled retry;
it must not be used as a precise per-transaction remaining-time oracle.

Result directory:

- `/home/bxcui/gem5/benchmarks/results/water_conflict_progress_paired_n64_s3_p16_20260822`.

## Interpretation

The measurements explain why commit-ready deferral had zero candidates:
Water's first conflict normally occurs after only one or two retired
instructions, around 18% of the successful retry's instruction length.  These
victims are not already at the commit boundary.

The larger opportunity is repeated rollback.  The 63 retry chains suffered 66
additional aborts, and median conflict-to-success recovery latency was about
1,088 cycles versus about 136 cycles for the final successful attempt.  The
dominant avoidable cost is therefore retry-chain contention and backoff, not
the loss of a nearly completed first attempt.

This experiment does not prove that waiting for a writer always hurts.  It
does prove that a policy should not protect every first-time reader merely
because it conflicts, and that cycle-only prediction is not reliable enough
for a precise threshold.

## Next optimization

Implement bounded retry-priority conflict handling:

1. A reader becomes protected only after at least one conflict abort.
2. A committing writer defers only when its write set intersects the protected
   retry's read set.
3. Competing protected transactions use a total priority order: more prior
   aborts first, then earlier retry begin tick, then lower context ID.
4. A short bound (initially 32, 64, and 128 cycles) guarantees progress.
5. Measure protected candidates, repeated aborts avoided, forced overrides,
   total aborts, simTicks, and XTT.

The first optimization matrix should be Water 64/16 Basic versus bounds
32/64/128, with Water 216/16 as the low-conflict guard.  Only a promising bound
should then be expanded to 2/4/8/16 cores.  The main success criterion is fewer
repeated aborts and lower simTicks without changing XTT; comparison with MESI
is not required to select the internal TCC policy.

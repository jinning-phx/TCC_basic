# STAMP predictable-profile validation report (2026-10-22)

## 1. Objective

This stage checks that the previously implemented predictability mechanisms can
operate together on real transactional applications.  It is a validation and
measurement stage, not yet a proof of a tight universal worst-case latency.

The required acceptance conditions for every point are:

1. the application-specific correctness oracle reports `valid=1` (or an
   equivalent successful result);
2. the simulator exits normally;
3. at least one transaction commits;
4. no enforced deadline abort occurs;
5. all enabled phase-accounting, response-bound, recovery-bound, token-hold,
   FIFO handoff, and idle-head invariants report zero violations.

## 2. Configuration

- gem5: 25.1.0.1, `build/X86_TCC_OPT/gem5.opt`
- CPU: `TimingSimpleCPU`
- cores: 4, 8, and 16
- Ruby TCC mode: strict FIFO commit order
- network: `SimpleNetwork`, `Crossbar`, physical virtual-network channels
- memory: one directory, `SimpleMemory`, 1 GiB/s configured bandwidth
- commit path: event driven, isolated commit network, protected commit-memory
  service, same-line commit-drain reservation
- conflict recovery: retry-abort bound 1 with enforced recovery
- enabled checks: recovery phases, logical retry gap, execution and terminal
  pre-token deadlines, composed logical-attempt bound, token hold, FIFO
  release-to-grant, idle-head-to-grant, and protected-service phase deadlines
- initial measurement bounds: `1,000,000,000` cycles

The large initial bounds are deliberate.  They let the run measure observed
maxima and check accounting consistency without prematurely rejecting an
application.  Therefore, zero bound violations in this matrix does **not**
mean that one billion cycles is a useful WCL bound.  The measured maxima are
inputs to the next, tighter certification sweep.

## 3. Reproduction entry point

```bash
STAMP_ROOT=<patched-stamp-root> \
OUT_ROOT=<result-root> \
BENCHMARKS="kmeans genome ssca2" \
CORES="4 8 16" \
SSCA2_SCALE=12 \
bash util/tcc_experiments/stamp/run_stamp_predictable_profile.sh
```

The script produces the normal STAMP `summary.tsv` plus a compact
`predictability.tsv`.  A failed or timed-out point is retained as `FAIL`; it no
longer prevents already completed points from being summarized.  `RUN=0` can
be used to regenerate the predictability table from existing result files
without rerunning gem5.

## 4. Completed results

| application | cores | oracle | simTicks | commits | aborts | abort rate | max token hold |
|---|---:|---|---:|---:|---:|---:|---:|
| Kmeans (`color100`, `m=n=4`) | 4 | PASS | 4,121,457,000 | 137 | 56 | 29.02% | 2,056 |
| Kmeans (`color100`, `m=n=4`) | 8 | PASS | 4,237,728,500 | 141 | 116 | 45.14% | 8,427 |
| Kmeans (`color100`, `m=n=4`) | 16 | PASS | 4,474,539,500 | 149 | 116 | 43.77% | 13,885 |
| Genome | 4 | PASS | 1,723,084,000 | 385 | 16 | 3.99% | 20,369 |
| Genome | 8 | PASS | 2,057,693,500 | 384 | 43 | 10.07% | 38,280 |
| Genome | 16 | PASS | 2,881,685,500 | 392 | 58 | 12.89% | 19,363 |
| SSCA2 scale 12 | 4 | PASS | 81,345,761,000 | 23,647 | 30 | 0.13% | 1,993 |
| SSCA2 scale 12 | 8 | PASS | 82,812,467,000 | 23,655 | 100 | 0.42% | 3,684 |
| SSCA2 scale 12 | 16 | PASS | 85,286,136,000 | 23,671 | 211 | 0.88% | 14,443 |

For all completed points:

- application oracle: PASS;
- deadline aborts: 0;
- summed enabled invariant/bound violations: 0.

SSCA2 observed the following layered maxima:

- maximum logical response (4/8/16 cores): 3,122 / 7,411 / 42,005 cycles;
- maximum retry recovery: 1,588 / 5,108 / 35,588 cycles;
- maximum token hold: 1,993 / 3,684 / 14,443 cycles;
- maximum checked collect: 1,842 / 3,533 / 14,292 cycles;
- maximum checked install: 316 / 317 / 323 cycles;
- maximum checked release: 24 / 24 / 24 cycles;
- protected token arms equal completions at every point;
- protected service phase arms equal completions at every point;
- same-line blocks: 0 at all three SSCA2 points.

Across all nine completed Kmeans, Genome, and SSCA2 points, the observed
envelope is:

- maximum logical response: 231,046 cycles (Genome/16);
- maximum retry recovery: 114,659 cycles (Genome/16);
- maximum token hold: 38,280 cycles (Genome/8);
- maximum checked collect: 14,292 cycles (SSCA2/16);
- maximum checked install: 2,786 cycles (Genome/4);
- maximum checked release: 45 cycles (Genome/4).

These are empirical maxima, not proofs.  They establish which phases need the
largest guard margins in the finite-bound rerun.

## 5. SSCA2 input investigation

The official STAMP README recommends `-s13 -i1.0 -u1.0 -l3 -p3` for simulated
runs.  In this port, scales 10 and 11 enter the small-scale generator path and
fail in glibc allocation code before the first transaction (`commits=0`).
These runs are input/application failures and are not TCC failures or positive
evidence.

Scale 13 did not finish within the first eight-minute pilot.  Source inspection
showed that scale 12 enters the same `SCALE >= 12` generator path and halves
the vertex count (4,096 rather than 8,192), so scale 12 was selected as the
minimum practical validation input.  Its 4/8/16-core points all completed
successfully.

## 6. Interpretation

- Kmeans supplies a high-conflict case: abort rate reaches about 45%, while
  retry recovery and all enabled accounting contracts remain valid.
- Genome supplies a medium-conflict case with longer observed token holds.
- SSCA2 supplies a high-commit-volume, low-conflict graph workload: more than
  23 thousand commits per point; abort rate rises from 0.13% at four cores to
  0.88% at sixteen cores.
- SSCA2's maximum logical response rises from 3,122 to 42,005 cycles between
  four and sixteen cores.  The increase is concentrated in collect/recovery,
  while install remains around 316--323 cycles and release remains 24 cycles.
  A core-count-independent tight bound therefore cannot be inferred from the
  four-core observation.
- The completed points show that application correctness, real rollback,
  strict FIFO arbitration, protected commit service, and the layered timing
  instrumentation coexist on real applications.

They do not yet prove a universal WCL.  In particular, the initial bounds are
intentionally loose, only three STAMP applications are covered here, and the
long serial initialization of SSCA2 is not yet fast-forwarded.

## 7. Evidence locations

- Kmeans/Genome matrix:
  `results/stamp_predictable_matrix_20261022/`
- SSCA2 4-core scale-12 run:
  `results/stamp_predictable_ssca2_s12_long_20261022/`
- SSCA2 8/16-core scale-12 runs:
  `results/stamp_predictable_ssca2_s12_p8_20261022/` and
  `results/stamp_predictable_ssca2_s12_p16_20261022/`
- per-point evidence: `command.txt`, `config.ini`, `config.json`, `console.log`,
  `stats.txt`, `simulator.exit.status`, and `validation.status`
- aggregate evidence: `summary.tsv` and `predictability.tsv`

## 8. Next step

1. compute a conservative bound from the measured maxima plus explicit guard
   margins, then rerun with those finite bounds rather than `1e9`;
2. add an ROI checkpoint/fast-forward path before SSCA2's transactional
   region so input initialization is not repeatedly simulated;
3. extend the same oracle-plus-contract procedure to the remaining STAMP
   applications.

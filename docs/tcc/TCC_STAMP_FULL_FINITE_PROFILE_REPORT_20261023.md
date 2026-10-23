# Full-STAMP finite-profile report (2026-10-23)

## 1. Objective

This stage extends finite timing validation from Kmeans, Genome, and SSCA2 to
all eight STAMP applications.  The target is one reproducible four-core
configuration at four, eight, and sixteen cores in which:

1. every application-specific correctness oracle passes;
2. all configured runtime timing and accounting contracts pass;
3. no deadline abort is needed to finish the workload; and
4. no transaction is excluded from the ordinary WCL contract because of a
   read-set or write-set capacity overflow.

The result is an empirical gem5 contract for this configuration.  It is not a
universal hardware WCET proof.

## 2. Reproduction

```bash
STAMP_ROOT=<patched-stamp-root-with-TCC_ORACLE> \
OUT_ROOT=<result-root> \
CORES="4 8 16" \
SSCA2_SCALE=12 \
bash util/tcc_experiments/stamp/run_stamp_full_finite_profile.sh
```

The wrapper enables `REQUIRE_ZERO_OVERFLOW=1`.  The aggregate result is a
failure if any read overflow, write overflow, or serialized-overflow
transaction is observed, even when the application itself completes.

## 3. Why the tighter profile did not cover all STAMP applications

The earlier finite profile was calibrated on Kmeans, Genome, and SSCA2.  A
four-core pilot of the five remaining applications produced:

- Intruder: PASS;
- Vacation: PASS;
- Bayes: protected publish failed at 3,073 cycles with a 3,072-cycle bound;
- Yada: the same protected publish bound failed, and the workload also
  exceeded recovery and retry-gap assumptions;
- Labyrinth: application oracle passed, but ten runtime deadline aborts and
  nineteen timing-contract violations were recorded.

A measurement-only rerun with loose bounds established the natural maxima:

| application | max logical response | max recovery | max token hold | max install |
|---|---:|---:|---:|---:|
| Bayes | 169,634 | 80,261 | 4,536 | 4,141 |
| Labyrinth | 548,333 | 233,478 | 5,570 | 5,095 |
| Yada | 947,564 | 0 | 11,511 | 10,576 |

Yada also exposed two issues hidden by a simple PASS/FAIL result:

- maximum read set: 309 lines versus the original 192-line capacity;
- maximum write set: 154 lines versus the original 128-line capacity;
- four transactions entered serialized overflow fallback;
- maximum conflict abort-to-restart gap: about 717 thousand cycles.

Thus merely increasing the publish deadline would still have left four Yada
transactions outside the ordinary `H` and FIFO WCL claims.

## 4. Eight-core calibration

The initial eight-core run reused the four-core phase limits unchanged.  All
application oracles passed and no capacity overflow occurred, but the timing
contract rejected Labyrinth and Yada:

- Labyrinth: one ordinary terminal pre-token deadline abort;
- Yada: eight ordinary execution deadline aborts, one terminal pre-token
  deadline abort, and four recovery token-wait bound violations.

This is useful negative evidence: the four-core constants were not silently
declared valid at a larger core count.  A measurement-only rerun of just these
two applications, with the same finite capacities but loose timing limits,
localized the required increases:

| application | max ordinary execution | max token wait | max recovery token wait | max token hold |
|---|---:|---:|---:|---:|
| Labyrinth | 269,460 | 144,584 | 144,584 | 5,956 |
| Yada | 300,174 | 292,612 | 292,612 | 16,771 |

The service after token grant remained well below `H`; the extra delay was in
transaction execution and pre-token arbitration.  Therefore only those phase
limits and the corresponding FIFO admission/prepare limits were raised to the
next power of two, 524,288 cycles.  Publish, collect, release, and recovery
execution limits were not relaxed.

## 5. Full-STAMP finite configuration

The common 4/8/16-core profile uses:

| parameter | value |
|---|---:|
| read-set capacity | 512 lines |
| write-set capacity | 256 lines |
| private write buffer | 8,192 bytes |
| retry-abort bound, `R` | 2 |
| recovery pre-token | 64 cycles |
| recovery token wait | 524,288 cycles |
| recovery execution | 262,144 cycles |
| recovery commit | 32,768 cycles |
| logical retry gap | 1,048,576 cycles |
| ordinary execution | 524,288 cycles |
| ordinary terminal pre-token | 524,288 cycles |
| collect per line | 128 cycles |
| install per line | 96 cycles |
| L1 ACK per message | 2 cycles |
| release per line | 8 cycles |
| residual control | 256 cycles |
| idle-head/release-to-grant `A/G` | 524,288 cycles |
| commit-prepare retry budget | 524,288 |

For this configuration and a 256-line write-set capacity, gem5 composes:

```text
H = 60,804 cycles
B_recovery = 64 + 524,288 + 262,144 + 32,768
           = 819,264 cycles
B_attempt = 524,288 + 524,288 + 60,804
          = 1,109,380 cycles
B_response = 2 * (1,109,380 + 1,048,576) + 819,264
           = 5,135,176 cycles
```

The larger metadata capacity changes the analytical service bound but does
not change the Ruby cache hierarchy, network topology, or memory bandwidth.

## 6. Final four-core results

| application | oracle | simTicks | commits | aborts | max response | max recovery | max checked `H` |
|---|---|---:|---:|---:|---:|---:|---:|
| Bayes | PASS | 1,338,106,000 | 51 | 11 | 169,634 | 80,261 | 4,536 |
| Genome | PASS | 1,683,984,000 | 385 | 17 | 72,182 | 30,099 | 3,182 |
| Intruder | PASS | 935,213,000 | 52 | 20 | 38,585 | 10,632 | 1,925 |
| Kmeans | PASS | 4,049,727,500 | 137 | 82 | 6,755 | 2,690 | 1,121 |
| Labyrinth | PASS | 1,133,265,000 | 16 | 9 | 548,333 | 233,478 | 5,570 |
| SSCA2 scale 12 | PASS | 81,336,920,500 | 23,647 | 52 | 3,360 | 740 | 1,993 |
| Vacation | PASS | 4,433,100,000 | 64 | 7 | 50,898 | 10,012 | 2,065 |
| Yada | PASS | 2,420,794,000 | 61 | 23 | 502,880 | 232,283 | 17,711 |

For every point:

- deadline aborts: 0;
- enabled bound/accounting violations: 0;
- coverage errors: 0;
- read-set overflows: 0;
- write-set overflows: 0;
- serialized-overflow transactions: 0.

The largest logical response is 548,333 cycles at Labyrinth, 10.7% of the
configured 5,135,176-cycle bound.  The largest checked ordinary token hold is
17,711 cycles at Yada, 29.1% of `H=60,804`.

Removing Yada's overflow fallback changed its schedule: aborts increased from
5 to 23, while its maximum logical response decreased from 947,564 to 502,880
cycles.  This is expected because the transaction remains speculative instead
of acquiring the global token immediately at the old capacity threshold.

## 7. Final eight-core results

| application | oracle | simTicks | commits | aborts | max response | max recovery | max checked `H` |
|---|---|---:|---:|---:|---:|---:|---:|
| Bayes | PASS | 1,512,491,500 | 59 | 20 | 170,954 | 80,262 | 4,664 |
| Genome | PASS | 2,008,923,500 | 384 | 39 | 112,701 | 48,695 | 2,548 |
| Intruder | PASS | 1,093,359,500 | 56 | 50 | 75,357 | 26,504 | 4,445 |
| Kmeans | PASS | 4,169,186,500 | 141 | 189 | 21,540 | 9,109 | 3,040 |
| Labyrinth | PASS | 1,268,461,000 | 24 | 14 | 583,040 | 275,674 | 5,956 |
| SSCA2 scale 12 | PASS | 82,798,405,500 | 23,655 | 108 | 7,228 | 5,224 | 3,736 |
| Vacation | PASS | 4,738,467,000 | 64 | 7 | 132,739 | 0 | 2,064 |
| Yada | PASS | 2,497,837,500 | 76 | 30 | 717,374 | 302,385 | 16,771 |

The eight-core matrix is 8/8 PASS.  Every point has zero deadline aborts,
zero enabled timing/accounting violations, zero coverage errors, and zero
read/write-set overflows.  The largest observed response, Yada at 717,374
cycles, is 14.0% of the configured response bound.  The largest checked token
hold remains only 27.6% of `H`, confirming that pre-token work rather than
commit publication determines the profile increase.

## 8. Final sixteen-core results

| application | oracle | simTicks | commits | aborts | max response | max recovery | max checked `H` |
|---|---|---:|---:|---:|---:|---:|---:|
| Bayes | PASS | 1,823,081,000 | 75 | 48 | 170,811 | 80,297 | 9,851 |
| Genome | PASS | 2,862,570,000 | 393 | 60 | 219,937 | 52,303 | 4,049 |
| Intruder | PASS | 1,402,616,500 | 64 | 78 | 118,023 | 62,353 | 27,133 |
| Kmeans | PASS | 4,403,234,000 | 149 | 206 | 41,088 | 18,039 | 2,187 |
| Labyrinth | PASS | 1,482,503,000 | 40 | 43 | 580,223 | 270,553 | 12,987 |
| SSCA2 scale 12 | PASS | 85,292,945,500 | 23,671 | 216 | 37,620 | 24,757 | 12,067 |
| Vacation | PASS | 5,307,245,000 | 64 | 13 | 240,169 | 11,559 | 3,252 |
| Yada | PASS | 2,723,036,000 | 92 | 60 | 691,872 | 257,981 | 16,771 |

The sixteen-core matrix is also 8/8 PASS with zero deadline aborts,
violations, coverage errors, and capacity overflows.  Yada has the largest
logical response at 691,872 cycles (13.5% of the configured bound), while
Intruder has the largest checked token hold at 27,133 cycles (44.6% of `H`).
Thus the same finite constants cover all three evaluated core counts without
weakening the post-token service contract.

## 9. What this result proves

The matrix provides execution evidence that, for the stated gem5
configuration at four, eight, and sixteen cores, all eight STAMP programs can
simultaneously satisfy:

- application output correctness;
- real conflict abort and restart behavior;
- strict FIFO commit arbitration;
- finite execution, retry-gap, recovery, token-service, and publish bounds;
- exact phase accounting and commit-coverage conservation; and
- finite read/write-set capacities without overflow fallback.

Across the three core counts this is a 24/24 passing matrix.

It does not prove that the constants are tight or that they remain valid above
16 cores, on different memory/network parameters, or in a future RTL
implementation.  The earlier overflow-capacity Yada pilot exposed a long
restart gap, but the accepted finite-capacity profile no longer exhibits that
value.  The current 4/8/16-core gaps are separately decomposed in
`TCC_YADA_RETRY_GAP_PHASE_REPORT_20261023.md`.

## 10. Evidence

- initial tight-profile screen:
  `results/stamp_finite_remaining_p4_20261023/`
- measurement-only Bayes/Labyrinth/Yada run:
  `results/stamp_remaining_measurement_p4_20261023/`
- expanded-bound candidate:
  `results/stamp_remaining_finite_candidate_p4_20261023/`
- Yada capacity pilot:
  `results/stamp_full_finite_yada_capacity_p4_20261023/`
- final accepted four-core matrix (rerun with the shared 4/8/16-core profile):
  `results/stamp_full_finite_profile_capacity_p4_v2_20261023/`
- initial eight-core negative run:
  `results/stamp_full_finite_profile_capacity_p8_20261023/`
- eight-core Labyrinth/Yada loose-bound measurement:
  `results/stamp_full_finite_measure_p8_20261023/`
- final accepted eight-core matrix:
  `results/stamp_full_finite_profile_capacity_p8_v2_20261023/`
- final accepted sixteen-core matrix:
  `results/stamp_full_finite_profile_capacity_p16_20261023/`

Each point retains `command.txt`, `config.ini`, `config.json`, `console.log`,
`stats.txt`, `simulator.exit.status`, and `validation.status`.  Aggregate
results are in `summary.tsv` and `predictability.tsv`.

## 11. Next work

1. subdivide TimingSimpleCPU safe-suspension latency by outstanding CPU state;
2. quantify per-phase slack and determine which constants should scale with
   core count or topology;
3. derive the 512/256-entry metadata structures and service assumptions as
   explicit SystemC/RTL resources rather than treating them only as gem5
   parameters.

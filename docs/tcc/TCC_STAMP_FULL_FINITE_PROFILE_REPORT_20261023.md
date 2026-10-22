# Full-STAMP finite-profile report (2026-10-23)

## 1. Objective

This stage extends finite timing validation from Kmeans, Genome, and SSCA2 to
all eight STAMP applications.  The target is one reproducible four-core
configuration in which:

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
CORES=4 \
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

## 4. Full-STAMP finite configuration

The common four-core profile uses:

| parameter | value |
|---|---:|
| read-set capacity | 512 lines |
| write-set capacity | 256 lines |
| private write buffer | 8,192 bytes |
| retry-abort bound, `R` | 2 |
| recovery pre-token | 64 cycles |
| recovery token wait | 262,144 cycles |
| recovery execution | 262,144 cycles |
| recovery commit | 32,768 cycles |
| logical retry gap | 1,048,576 cycles |
| ordinary execution | 262,144 cycles |
| ordinary terminal pre-token | 262,144 cycles |
| collect per line | 128 cycles |
| install per line | 96 cycles |
| L1 ACK per message | 2 cycles |
| release per line | 8 cycles |
| residual control | 256 cycles |
| idle-head/release-to-grant `A/G` | 262,144 cycles |
| commit-prepare retry budget | 262,144 |

For four cores and a 256-line write-set capacity, gem5 composes:

```text
H = 60,804 cycles
B_recovery = 64 + 262,144 + 262,144 + 32,768
           = 557,120 cycles
B_attempt = 262,144 + 262,144 + 60,804
          = 585,092 cycles
B_response = 2 * (585,092 + 1,048,576) + 557,120
           = 3,824,456 cycles
```

The larger metadata capacity changes the analytical service bound but does
not change the Ruby cache hierarchy, network topology, or memory bandwidth.

## 5. Final four-core results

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

The largest logical response is 548,333 cycles at Labyrinth, 14.3% of the
configured 3,824,456-cycle bound.  The largest checked ordinary token hold is
17,711 cycles at Yada, 29.1% of `H=60,804`.

Removing Yada's overflow fallback changed its schedule: aborts increased from
5 to 23, while its maximum logical response decreased from 947,564 to 502,880
cycles.  This is expected because the transaction remains speculative instead
of acquiring the global token immediately at the old capacity threshold.

## 6. What this result proves

The matrix provides execution evidence that, for the stated four-core gem5
configuration, all eight STAMP programs can simultaneously satisfy:

- application output correctness;
- real conflict abort and restart behavior;
- strict FIFO commit arbitration;
- finite execution, retry-gap, recovery, token-service, and publish bounds;
- exact phase accounting and commit-coverage conservation; and
- finite read/write-set capacities without overflow fallback.

It does not prove that the constants are tight or that they remain valid at
8/16 cores, on different memory/network parameters, or in a future RTL
implementation.  In particular, Yada's long software-visible restart gap is
now bounded empirically but remains the dominant source of response-bound
slack.

## 7. Evidence

- initial tight-profile screen:
  `results/stamp_finite_remaining_p4_20261023/`
- measurement-only Bayes/Labyrinth/Yada run:
  `results/stamp_remaining_measurement_p4_20261023/`
- expanded-bound candidate:
  `results/stamp_remaining_finite_candidate_p4_20261023/`
- Yada capacity pilot:
  `results/stamp_full_finite_yada_capacity_p4_20261023/`
- final accepted full matrix:
  `results/stamp_full_finite_profile_capacity_p4_20261023/`

Each point retains `command.txt`, `config.ini`, `config.json`, `console.log`,
`stats.txt`, `simulator.exit.status`, and `validation.status`.  Aggregate
results are in `summary.tsv` and `predictability.tsv`.

## 8. Next work

1. repeat the full no-overflow profile at 8 cores, then 16 cores;
2. split Yada's abort-to-restart gap into simulator wakeup, pthread/barrier,
   and application scheduling components;
3. derive the 512/256-entry metadata structures and service assumptions as
   explicit SystemC/RTL resources rather than treating them only as gem5
   parameters.

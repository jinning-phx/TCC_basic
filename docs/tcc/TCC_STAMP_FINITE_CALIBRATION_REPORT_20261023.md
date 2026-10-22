# STAMP finite-bound calibration report (2026-10-23)

## 1. Objective and claim boundary

This stage replaces the exploratory `1,000,000,000`-cycle settings used by
the predictable-profile sweep with finite, phase-specific regression bounds.
It checks that real STAMP executions satisfy the complete runtime timing
contract while preserving application correctness.

The result is an **empirically calibrated conditional bound for the modeled
gem5 configuration**.  It is not yet a universal RTL WCET proof: the bounds
depend on the stated core count, write-set capacity, network, memory service,
workloads, and enforced abort/recovery policy.

## 2. Reproduction entry point

```bash
STAMP_ROOT=<patched-stamp-root-with-TCC_ORACLE> \
OUT_ROOT=<result-root> \
BENCHMARKS="kmeans genome ssca2" \
CORES="4 8 16" \
SSCA2_SCALE=12 \
bash util/tcc_experiments/stamp/run_stamp_finite_calibration.sh
```

The wrapper calls `run_stamp_predictable_profile.sh`.  The latter now accepts
`RETRY_ABORT_BOUND` explicitly, checks the FIFO WCL and FIFO end-to-end
contracts, and verifies three coverage-conservation equations in addition to
the application oracle and zero-violation gates.

## 3. Modeled configuration

- gem5 25.1.0.1, `build/X86_TCC_OPT/gem5.opt`
- `TimingSimpleCPU`, 4, 8, and 16 cores
- Ruby TCC strict FIFO arbitration
- one directory and `SimpleMemory` at 1 GiB/s
- `SimpleNetwork`, `Crossbar`, physical virtual-network channels
- isolated commit network and protected commit-memory service
- event-driven commit wakeup
- retry-bound serialized recovery
- STAMP Kmeans, Genome, and SSCA2 scale 12

Every accepted point must satisfy all of the following:

1. the benchmark-specific `TCC_ORACLE` passes;
2. gem5 exits normally and at least one transaction commits;
3. no runtime deadline abort fires;
4. all enabled accounting and finite-bound violation counters are zero;
5. every successful commit is classified as an ordinary, recovery, or
   overflow token hold;
6. protected token and protected service-phase arms equal completions plus
   cancellations.

## 4. Final finite contract

| quantity | bound (cycles/count) | rationale |
|---|---:|---|
| retry aborts per logical transaction, `R` | 2 | Genome observed one repeated conflict before serialized recovery completed |
| recovery pre-token | 64 | measured maximum was 28 |
| recovery token wait | 131,072 | measured maximum was 106,538 in the exploratory matrix |
| recovery execution | 65,536 | measured maximum was 35,768 |
| recovery commit | 8,192 | measured maximum was 5,496 |
| abort-to-restart gap | 8,192 | measured maximum was 5,568 |
| ordinary execution | 131,072 | final maximum was 123,465 |
| ordinary terminal pre-token | 131,072 | exploratory maximum was 101,214 |
| collect per write-set line | 128 | exploratory maximum collect was 14,292 cycles for capacity 128 |
| install per write-set line | 24 | exploratory maximum install was 2,786 cycles for capacity 128 |
| L1 ACK per message | 2 | finite model assumption used in the capacity composition |
| release per write-set line | 8 | exploratory maximum release was 45 cycles |
| residual control | 256 | explicit finite control allowance |
| idle-head/release-to-grant, `A/G` | 131,072 | strict FIFO admits before commit-data preparation, so this interval includes bounded pre-token preparation |
| commit-prepare retry budget | 131,072 | at most one polling failure per cycle; the pre-token time deadline remains authoritative |

For a 128-line write-set capacity and 16 cores, the configured ordinary token
service bound is:

```text
H = 22,340 cycles
```

The configured FIFO bounds reported by gem5 are:

| cores | `H` | FIFO WCL | FIFO end-to-end WCL | logical response |
|---:|---:|---:|---:|---:|
| 4 | 21,316 | 478,481 | 609,552 | 788,168 |
| 8 | 21,316 | 1,088,033 | 1,219,104 | 788,168 |
| 16 | 22,340 | 2,323,521 | 2,454,592 | 790,216 |

For the 16-core point, the composition is:

```text
WCL_FIFO = (N - 1) * (H + G) + H + 1 = 2,323,521 cycles
WCL_FIFO_E2E = A + WCL_FIFO - 1          = 2,454,592 cycles
```

The ordinary-attempt and recovery compositions are:

```text
B_attempt  = B_execution + B_pretoken + H
           = 131,072 + 131,072 + 22,340 = 284,484 cycles
B_recovery = 64 + 131,072 + 65,536 + 8,192
           = 204,864 cycles
B_response = R * (B_attempt + B_retry_gap) + B_recovery
           = 2 * (284,484 + 8,192) + 204,864
           = 790,216 cycles
```

`B_response` is the enforced successful logical-transaction contract under
the retry/recovery policy.  The larger FIFO WCL is a structural arbitration
bound; a request that reaches the narrower pre-token deadline is aborted and
recovered instead of waiting for the full structural WCL.

## 5. Calibration findings

The failed probes were retained because they identify real modeling
assumptions rather than merely supplying numbers to increase:

- A commit-prepare budget of 1 re-aborted a serialized recovery and violated
  the original `R=1` assumption.
- With preparation budget 512 and `A/G=16`, Genome produced one FIFO handoff
  and two idle-head deadline aborts.  Changing `A/G` to 32 moved the same
  aborts from cycle 17 to cycle 33.  This proved that the problem was not a
  small arbitration constant.
- Code inspection showed that strict FIFO registration occurs before
  `prepareCommitData()`.  Consequently, the head can legitimately wait for a
  stable write-set snapshot while it already owns the `A/G` epoch.  `A/G`
  must therefore cover that bounded pre-token interval.
- A 512-count preparation budget was also observed to abort at failure 513.
  The final budget is aligned with the pre-token time bound, preventing a
  polling-count guard from pre-empting the time-based contract.
- Genome observed a maximum of two restartable aborts in one logical episode.
  The profile now exposes `RETRY_ABORT_BOUND`, and the finite wrapper uses 2.

These changes do not silently ignore violations: all runtime enforcement and
zero-violation gates remain enabled.

## 6. Final 4/8/16-core results

| application | cores | oracle | simTicks | commits | aborts | max logical response | max recovery | max checked `H` |
|---|---:|---|---:|---:|---:|---:|---:|---:|
| Kmeans | 4 | PASS | 4,049,727,500 | 137 | 82 | 6,755 | 2,690 | 1,121 |
| Kmeans | 8 | PASS | 4,169,186,500 | 141 | 189 | 21,540 | 9,109 | 3,040 |
| Kmeans | 16 | PASS | 4,403,234,000 | 149 | 206 | 41,088 | 18,039 | 2,187 |
| Genome | 4 | PASS | 1,683,984,000 | 385 | 17 | 72,182 | 30,099 | 3,182 |
| Genome | 8 | PASS | 2,008,923,500 | 384 | 39 | 112,701 | 48,695 | 2,548 |
| Genome | 16 | PASS | 2,862,570,000 | 393 | 60 | 219,937 | 52,303 | 4,049 |
| SSCA2 scale 12 | 4 | PASS | 81,336,920,500 | 23,647 | 52 | 3,360 | 740 | 1,993 |
| SSCA2 scale 12 | 8 | PASS | 82,798,405,500 | 23,655 | 108 | 7,228 | 5,224 | 3,736 |
| SSCA2 scale 12 | 16 | PASS | 85,292,945,500 | 23,671 | 216 | 37,620 | 24,757 | 12,067 |

All nine points report:

- deadline aborts: 0;
- enabled bound/accounting violations: 0;
- coverage errors: 0;
- commit-prepare budget aborts: 0;
- retry-abort-bound violations: 0;
- FIFO head-transfer exclusions: 0.

Additional 16-core observed maxima were:

| application | max execution | max terminal pre-token | max retry gap | max `A/G` sample | max prepare failures |
|---|---:|---:|---:|---:|---:|
| Kmeans | 19,139 | 17,899 | 2,512 | 1 | 0 |
| Genome | 123,465 | 46,983 | 6,078 | 942 | 941 |
| SSCA2 scale 12 | 12,423 | 8,986 | 2,108 | 1 | 0 |

The maximum retry-abort episode reaches 2 in each core-count group and never
exceeds the configured bound.  The largest logical response is 219,937 cycles
at Genome/16, 27.8% of its configured 790,216-cycle response bound.  The
largest checked ordinary token hold is 12,067 cycles at SSCA2/16, 54.0% of
the configured 22,340-cycle `H` bound.

## 7. Evidence locations

- final accepted 4/8-core matrix:
  `results/stamp_finite_calibration_p4_p8_20261023/`
- final accepted 16-core matrix:
  `results/stamp_finite_calibration_final_p16_20261023/`
- accepted independent Genome confirmation:
  `results/stamp_finite_calibration_genome_p16_oracle_20261023/`
- `A/G=32` diagnostic:
  `results/stamp_finite_calibration_genome_p16_ga32_20261023/`
- `A/G=131072`, prepare-budget 512 diagnostic:
  `results/stamp_finite_calibration_genome_p16_ga131072_20261023/`
- per-point evidence: `command.txt`, `config.ini`, `config.json`,
  `console.log`, `stats.txt`, `simulator.exit.status`, and
  `validation.status`
- aggregate evidence: `summary.tsv` and `predictability.tsv`

## 8. Conclusion and next work

The finite profile is reproducible and passes 9/9 real STAMP 4/8/16-core
points with one common set of primitive timing parameters.
This establishes that the implemented correctness oracle, conflict rollback,
strict FIFO arbitration, serialized retry recovery, protected commit service,
and layered finite timing checks can operate together under one shared finite
configuration.

The next priority is to turn empirical constants into architectural
assumptions suitable for SystemC/RTL:

1. separate FIFO arbitration delay from head commit-data preparation in the
   state machine, or explicitly retain the combined `G` definition;
2. derive per-line collect/install/release service bounds from fixed buffer,
   NoC, and memory-controller parameters;
3. run the same finite profile on the remaining STAMP applications, then
   identify whether a single parameter set covers the intended deployment
   envelope.

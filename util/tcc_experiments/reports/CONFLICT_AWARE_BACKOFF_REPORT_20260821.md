# Conflict-aware backoff implementation and experiment report

Date: 2026-08-21

## Objective

Implement retry backoff inside Basic TCC and evaluate it with `Basic` versus
`Basic+Backoff`.  This comparison deliberately keeps the protocol, CPU, cache,
memory, program, input, and transaction boundaries fixed.  MESI cache-hierarchy
matching remains a separate baseline task and does not block this internal TCC
optimization.

## Implementation

The TCC sequencer now counts consecutive conflict aborts per core.  An enabled
backoff uses a bounded exponential delay and a deterministic per-core skew.  A
successful commit or explicit abort resets the consecutive-conflict state.
Backoff is disabled by default, preserving the prior one-cycle restart.

Configuration parameters:

- `--tcc-conflict-backoff-base-cycles`
- `--tcc-conflict-backoff-max-cycles`
- `--tcc-conflict-backoff-core-skew-cycles`

New statistics:

- `m_tcc_conflict_backoff_events`
- `m_tcc_conflict_backoff_cycles`
- `m_tcc_max_consecutive_conflict_aborts`

The calculated delay is passed to the CPU `TmRestartEvent`; therefore the
mechanism changes simulated execution timing rather than only collecting a
counter.

## Build and regression

- gem5: 25.1.0.1
- protocol/build: `X86_TCC/gem5.opt`
- CPU: `TimingSimpleCPU`
- default backoff: disabled (`base=0`)

The two-core forced RAW-conflict microbenchmark passed with and without
backoff.  Both runs rolled the child transaction back, reread the committed
value 5, and produced final value 15.

| Case | simTicks | Commits | Conflict aborts | Backoff events | Backoff cycles |
|---|---:|---:|---:|---:|---:|
| off (`0/512/0`) | 5,156,500 | 2 | 1 | 0 | 0 |
| enabled (`16/128/4`) | 5,164,500 | 2 | 1 | 1 | 17 |

The enabled run adds exactly 8,000 ticks.  At 500 ticks per CPU cycle this is
16 cycles beyond the old one-cycle restart, directly confirming that the
configured 17-cycle delay entered the event schedule.

## Water-Nsquared parameter screening

Common configuration: 64 molecules, 16 cores, 1 timestep, Basic TCC,
`TimingSimpleCPU`.  All cases passed and produced XTT 10.0255.  Commit count
(1,264) and commit-packet bytes (102,272) were identical.

| Case (base/max/skew) | simTicks | Change vs off | Aborts | Abort rate | Max consecutive |
|---|---:|---:|---:|---:|---:|
| off (0/512/0) | 6,054,272,500 | baseline | 258 | 16.9514% | 24 |
| b4 (4/128/15) | 6,058,383,000 | +0.0679% | 281 | 18.1877% | 14 |
| b16 (16/256/15) | 6,056,579,500 | +0.0381% | 263 | 17.2233% | 19 |
| b64 (64/512/15) | 6,049,096,000 | -0.0855% | 164 | 11.4846% | 16 |
| b128 (128/1024/15) | 6,050,596,500 | -0.0607% | 99 | 7.2634% | 7 |
| b256 (256/2048/15) | 6,048,793,500 | -0.0905% | 43 | 3.2900% | 7 |

Short delays (`b4`, `b16`) do not break the conflicting execution phase and
slightly hurt performance.  `b256` has the lowest simulated time and reduces
aborts by 83.33%, but the total-cycle improvement is only 0.0905%.  Most Water
execution time is therefore outside recoverable conflict waste.

## Three-timestep confirmation

Common configuration: 64 molecules, 16 cores, 3 timesteps.  Both runs passed,
produced XTT 10.0248, committed 2,560 transactions, and sent 204,800 modeled
commit-packet bytes.

| Case | simTicks | Aborts | Abort rate | Max consecutive | Backoff cycles |
|---|---:|---:|---:|---:|---:|
| off | 7,061,801,500 | 549 | 17.6584% | 26 | 0 |
| b256 | 7,055,023,000 | 106 | 3.9760% | 7 | 63,646 |

`b256` reduces aborts by 80.69% and simulated time by 0.0960%, while preserving
the application result and committed work.

## Low-conflict control

Common configuration: 216 molecules, 16 cores, 1 timestep.  All cases passed,
produced XTT 9.21751, committed 4,000 transactions, sent 343,040 modeled
commit-packet bytes, and had exactly 33,483,350,500 simulated ticks.

| Case | simTicks | Aborts | Abort rate | Commit retries | Wait cycles |
|---|---:|---:|---:|---:|---:|
| off | 33,483,350,500 | 29 | 0.7198% | 88 | 63,680 |
| b64 | 33,483,350,500 | 43 | 1.0636% | 86 | 63,664 |
| b256 | 33,483,350,500 | 25 | 0.6211% | 76 | 63,584 |

Neither enabled configuration changes total simulated time.  `b64` increases
the already small abort count, whereas `b256` reduces it by 13.79%.  The
low-conflict control therefore shows no performance regression and favors
`b256`, while also showing that a fixed delay does not monotonically improve
every conflict pattern.

## Interpretation

The implementation is functionally active and substantially reduces repeated
conflict aborts.  It is not yet a large overall speedup: the best measured
improvement is about 0.1%, because commit arbitration, transaction execution,
synchronization, and nontransactional work dominate total time.  The proper
claim is therefore “large conflict reduction with a small positive performance
effect,” not “large application speedup.”  The current recommended candidate
is `base=256`, `max=2048`, `skew=15`; the next refinement should enable or scale
that delay from a recent per-core conflict signal so that low-conflict phases
do not receive an unnecessarily strong fixed policy.

## Reproduction paths

- Script: `util/tcc_experiments/run_water_conflict_backoff.sh`
- Microbenchmark results:
  `/home/bxcui/gem5/benchmarks/results/tcc_backoff_micro_20260821`
- 64-molecule screening:
  `/home/bxcui/gem5/benchmarks/results/water_conflict_backoff_20260821`
- Strong-backoff screening:
  `/home/bxcui/gem5/benchmarks/results/water_conflict_backoff_strong_20260821`
- Three-timestep confirmation:
  `/home/bxcui/gem5/benchmarks/results/water_conflict_backoff_3step_20260821`
- 216-molecule low-conflict control:
  `/home/bxcui/gem5/benchmarks/results/water_conflict_backoff_n216_20260821`
- 216-molecule `b256` control:
  `/home/bxcui/gem5/benchmarks/results/water_conflict_backoff_n216_b256_20260821`

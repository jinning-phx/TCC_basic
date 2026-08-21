# gem5 v25 TCC eager conflict abort optimization

## Objective

The existing Basic TCC marks a transaction doomed when it observes a conflicting
remote commit, but delays rollback until the transaction reaches `m5_tm_commit`.
This experiment evaluates an optional eager path that stops the affected
`TimingSimpleCPU` at a safe boundary, discards the speculative transaction,
restores its architectural checkpoint, and retries immediately.  The feature is
disabled by default and is enabled with `--tcc-eager-conflict-abort`.

## Implementation

- `TCCSequencer::tccObserveCommitLine` triggers `tmAbort(true)` as soon as a
  remote commit line intersects the local read set, then schedules a restart.
- The common restart path owns the saved register/PC checkpoint, waits until the
  CPU is safely suspended, waits for Ruby rollback completion, restores the
  checkpoint, and reactivates the context.
- `TimingSimpleCPU` services an asynchronous suspend at translation, instruction
  fetch, instruction-response, or data-response boundaries.  Before restart it
  squashes stale decoded instruction state, resets the decoder and fetch offset,
  and clears the old trace record.
- `m_tcc_eager_conflict_aborts` counts conflicts that take the eager path.
- The existing conflict-aware backoff remains independent.  This lets the
  experiments distinguish eager abort, backoff, and their combination.

## Correctness and focused microbenchmarks

All tests used gem5 25.1.0.1, `X86_TCC`, Ruby TCC, and
`TimingSimpleCPU`.

| Test | Configuration | Result | Key evidence |
|---|---|---|---|
| Delayed conflict control | `tcc_clone_conflict_v25`, 2 cores | PASS | final value 15; 1 conflict abort; 5,156,500 ticks |
| Eager conflict | same plus eager flag | PASS | final value 15; 1 eager abort; 3,192,500 ticks |
| TM smoke | `tm_smoke_v25`, 1 core, eager flag | PASS | 1 explicit abort, 1 commit, 0 eager conflicts |
| Independent transactions | `tcc_arbiter_pthread_v25 2`, 2 cores, eager flag | PASS | 32 commits/core, 0 aborts, 0 eager conflicts |

Eager restart reduces the forced-conflict microbenchmark by 38.0879% in
`simTicks` and by 45.7299% in simulated instructions (7,330 to 3,978), while
preserving the expected rollback and final value.  The no-conflict test confirms
that the enabled mechanism does not manufacture aborts.

## Water-Nsquared high-conflict comparison

Common configuration: 64 molecules, 3 timesteps, 16 cores, Basic TCC,
`TimingSimpleCPU`; backoff is `base=256`, `max=2048`, `core skew=15` where
enabled.  Every case exited normally, produced XTT 10.0248, committed 2,560
transactions, and sent 204,800 modeled commit-packet bytes.

| Case | simTicks | Change vs delayed | Instructions | Aborts | Abort rate | Eager aborts |
|---|---:|---:|---:|---:|---:|---:|
| Delayed | 7,061,801,500 | baseline | 17,467,743 | 549 | 17.6584% | 0 |
| Eager only | 7,070,310,000 | +0.1205% | 17,464,578 | 780 | 23.3533% | 780 |
| Backoff only | 7,055,023,000 | -0.0960% | 17,466,323 | 106 | 3.9760% | 0 |
| Eager + backoff | 7,049,854,500 | **-0.1692%** | 17,465,563 | 115 | 4.2991% | 115 |

Eager-only execution removes doomed instructions, but retries too quickly and
increases repeated conflicts.  Backoff-only suppresses repeated conflicts but
still executes doomed work until the commit boundary.  Combining them is the
best measured case: it improves total time by 0.1692% versus delayed Basic TCC
and by 0.0733% versus backoff alone.  The gain is real but small because most
Water time is computation and synchronization outside recoverable conflict
waste.

## Parameter sensitivity

A 64-molecule, 16-core, 1-timestep screen tested eager backoff bases 64, 128,
256, 512, and 1024 cycles (maximum delay eight times the base, 15-cycle core
skew).  All five cases passed.  Abort count fell from 149 at base 64 to 25 at
base 1024, but minimum abort count did not imply minimum runtime.  Three-step
confirmation gave:

| Eager backoff | simTicks | Aborts | Abort rate | Result |
|---|---:|---:|---:|---|
| base 64 / max 512 | 7,062,523,500 | 365 | 12.4786% | 0.0102% slower than delayed |
| base 256 / max 2048 | **7,049,854,500** | 115 | 4.2991% | best |
| base 1024 / max 8192 | 7,055,023,000 | 68 | 2.5875% | over-delayed; equal to backoff-only time |

The selected candidate remains base 256, max 2048, and skew 15.  Stronger
backoff reduces aborts further but loses performance to intentional waiting.

## Low-conflict control

Water-Nsquared with 216 molecules, 1 timestep, and 16 cores passed with XTT
9.21751.  Eager+backoff committed 4,000 transactions, aborted 25 (0.6211%),
and produced 33,483,350,500 ticks.  This is exactly the historical
backoff-only `simTicks`, commit count, abort count, packet bytes (343,040), and
XTT for the same input.  Retry and wait counters differed by one retry and
eight cycles (77/63,592 versus 76/63,584), but did not change completion time.
The selected combination therefore has no measured low-conflict performance
regression in this deterministic control.

## Reproduction

- Runner: `util/tcc_experiments/run_water_eager_abort.sh`
- Conflict microbenchmark:
  `/home/bxcui/gem5/benchmarks/results/tcc_eager_abort_micro_squash_20260821`
- Regression tests:
  `/home/bxcui/gem5/benchmarks/results/tcc_eager_abort_regression_20260821`
- High-conflict four-case matrix:
  `/home/bxcui/gem5/benchmarks/results/water_eager_abort_n64_s3_20260821`
- One-timestep parameter screen:
  `/home/bxcui/gem5/benchmarks/results/water_eager_abort_screen_n64_s1_20260821`
- Three-timestep boundary confirmation:
  `/home/bxcui/gem5/benchmarks/results/water_eager_abort_confirm_n64_s3_20260821`
- Low-conflict control:
  `/home/bxcui/gem5/benchmarks/results/water_eager_abort_n216_s1_rerun_20260821`

## Conclusion

The eager mechanism is functionally active: a conflict now changes execution
before the transaction reaches its original commit, restores registers and PC,
and eliminates doomed instructions in the focused microbenchmark.  It must not
be presented as a stand-alone universal speedup; eager retry without contention
control increases Water conflicts.  The supported result is that eager abort
plus conflict-aware backoff expands the best high-conflict Water improvement
from 0.0960% to 0.1692%, with a 38.0879% focused-microbenchmark reduction and
no measured regression in the 216-molecule low-conflict control.

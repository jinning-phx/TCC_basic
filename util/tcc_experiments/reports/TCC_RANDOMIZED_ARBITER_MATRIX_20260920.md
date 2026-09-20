# Randomized TCC Arbiter Matrix — 2026-09-20

## Purpose

Apply the same reproducible, conflict-heavy transactional workload to Basic,
FIFO, and single-timestamp commit arbitration.  Every point must pass both the
program final-state oracle and the independent transaction-trace checker.

## Configuration

- gem5 25.1.0.1, Ruby TCC
- TimingSimpleCPU, 2 cores
- 128 successful logical transactions per core
- Eight shared cache-line-aligned cells
- Two atomic increments per transaction
- Seeds: 1, 19, 73
- Basic: `build/X86_TCC/gem5.opt`
- FIFO: `build/X86_TCC_OPT/gem5.opt`
- Timestamp: `build/X86_TCC/gem5.opt --tcc-timestamp-commit-arbiter`

The FIFO binary was rebuilt after the trace/datapath fix so all modes use the
same source revision.

Reproduce with:

```bash
util/tcc_verify/run_randomized_arbiter_matrix.sh
```

## Results

| Mode | Seed | Program | Trace | Commits | Aborts | Abort rate | Commit wait | Max wait | Timestamp HOL | simTicks |
|---|---:|:---:|:---:|---:|---:|---:|---:|---:|---:|---:|
| Basic | 1 | PASS | PASS | 256 | 75 | 22.6586% | 4,224 | 332 | 0 | 108,056,000 |
| FIFO | 1 | PASS | PASS | 256 | 75 | 22.6586% | 4,224 | 332 | 0 | 108,056,000 |
| Timestamp | 1 | PASS | PASS | 256 | 83 | 24.4838% | 44,368 | 1,472 | 35,824 | 111,860,500 |
| Basic | 19 | PASS | PASS | 256 | 85 | 24.9267% | 4,256 | 332 | 0 | 110,919,000 |
| FIFO | 19 | PASS | PASS | 256 | 85 | 24.9267% | 4,256 | 332 | 0 | 110,919,000 |
| Timestamp | 19 | PASS | PASS | 256 | 77 | 23.1231% | 44,625 | 1,792 | 41,808 | 115,234,000 |
| Basic | 73 | PASS | PASS | 256 | 90 | 26.0116% | 4,272 | 332 | 0 | 112,744,000 |
| FIFO | 73 | PASS | PASS | 256 | 90 | 26.0116% | 4,272 | 332 | 0 | 112,744,000 |
| Timestamp | 73 | PASS | PASS | 256 | 87 | 25.3644% | 44,552 | 1,856 | 41,104 | 115,040,000 |

## Interpretation

All 9/9 points are correct.  Basic and FIFO are cycle-identical for these
two-core runs.  The workload rarely presents a queue of simultaneously eligible
commit requests long enough for FIFO ordering to differ from immediate Basic
grants.

Timestamp increases simTicks by 3.52%, 3.89%, and 2.04% relative to Basic.  Its
commit-wait total is about 10.4 times Basic, and maximum observed commit wait
rises from 332 cycles to 1,472–1,856 cycles.  The timestamp-specific HOL counter
accounts for 35,824–41,808 cycles.  Abort count is not monotonically improved:
it is higher for seed 1 and lower for seeds 19 and 73.

Therefore the current single-timestamp policy is a correctness-preserving
ordering policy, not a demonstrated throughput optimization.  Its useful
research question is whether deterministic age order permits a defensible
worst-case latency bound, and whether that bound justifies its HOL cost.

## Claim boundary and next step

This matrix uses two workers.  It validates cross-arbiter correctness and exposes
timestamp HOL, but it does not yet stress a deep FIFO.  The next experiment
should use 4/8 cores with one logical worker per simulated core, then report the
same wait and HOL counters.  After that, inject malformed trace events to prove
the independent checker detects dirty reads, stale commits, duplicate terminals,
and missing aborts.

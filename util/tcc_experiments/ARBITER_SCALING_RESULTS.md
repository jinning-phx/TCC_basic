# TCC commit-arbiter scaling experiment

## Scope

This experiment compares the basic, FIFO, and adaptive TCC commit arbiters
after the TCC directory input-port wakeup fix.  All runs use gem5 25.1.0.1,
Ruby, `TimingSimpleCPU`, x86 SE mode, and 2/4/8/16 cores.

The SPLASH-3 inputs are reduced simulation inputs:

- LU: `-n128 -b16 -t`
- FFT: `-m12 -t`

## Real-application result matrix

| Workload | Policy | 2 cores | 4 cores | 8 cores | 16 cores |
|---|---|---|---|---|---|
| LU | basic | PASS | PASS | PASS | PASS |
| LU | FIFO | PASS | PASS | TIMEOUT (1200 s) | not run |
| LU | adaptive | PASS | PASS | PASS | not validated |
| FFT | basic | PASS | PASS | PASS | PASS |
| FFT | FIFO | PASS | PASS | PASS | TIMEOUT (180 s) |
| FFT | adaptive | PASS | PASS | TIMEOUT (180 s) | not run |

All completed FFT points reported a checksum difference of 0.000.  Completed
LU points reported `TEST PASSED`.  No completed point reported a transaction
abort or read/write-set overflow.

Successful optimized points were close to the basic policy:

| Workload | Policy | Cores | simTicks | Commits | Token retries | Average commit wait (cycles) |
|---|---|---:|---:|---:|---:|---:|
| LU | basic | 8 | 7,170,256,000 | 204 | 411 | 173.29 |
| LU | adaptive | 8 | 7,170,256,000 | 204 | 411 | 173.29 |
| FFT | basic | 4 | 4,143,101,000 | 1,920 | 422 | 44.61 |
| FFT | FIFO | 4 | 4,141,461,500 | 1,920 | 406 | 44.55 |
| FFT | adaptive | 4 | 4,142,290,000 | 1,920 | 408 | 44.56 |
| FFT | basic | 8 | 3,527,157,000 | 3,456 | 1,447 | 27.32 |
| FFT | FIFO | 8 | 3,531,282,500 | 3,456 | 1,711 | 27.95 |

These differences are too small and too incomplete to support an optimization
claim.  In particular, FIFO increases retries and simTicks for the completed
8-core FFT point.

## Timeout snapshots

The timeout cases were rerun for 30 seconds.  `SIGUSR1` was used to dump gem5
statistics before the process was terminated.

FIFO LU at 8 cores reached 2,607,747,491,250 simulated ticks and completed
171 of 204 transactions.  It recorded 377 token retries, zero aborts, and zero
remote conflicts.

Adaptive FFT at 8 cores reached 8,178,435,626,250 simulated ticks.  Every core
completed exactly 424 transactions, for 3,392 of the expected 3,456 commits.
It recorded 1,535 token retries, zero aborts, and zero remote conflicts.

The very large simulated-time growth without aborts or an exploding token
retry count indicates that these cases stop making progress after a commit
phase.  The equal per-core FFT progress is consistent with all threads waiting
at the same pthread barrier.

## Isolated arbiter test

`tcc_arbiter_pthread_v25.c` starts 2/4/8/16 pthreads together.  Each thread
performs 32 independent 32-line transactions.  There are no shared data lines
between transactions, so the test isolates commit-token contention from data
conflicts and SPLASH-3 barriers.

All 12 policy/core-count points passed within six host seconds:

| Policy | Cores | simTicks | Commits | Aborts | Token retries |
|---|---:|---:|---:|---:|---:|
| basic | 2 | 168,936,500 | 64 | 0 | 45 |
| basic | 4 | 183,333,000 | 128 | 0 | 45 |
| basic | 8 | 215,362,000 | 256 | 0 | 71 |
| basic | 16 | 292,282,500 | 512 | 0 | 195 |
| FIFO | 2 | 168,936,500 | 64 | 0 | 45 |
| FIFO | 4 | 183,333,000 | 128 | 0 | 45 |
| FIFO | 8 | 214,968,500 | 256 | 0 | 97 |
| FIFO | 16 | 293,048,500 | 512 | 0 | 253 |
| adaptive | 2 | 168,936,500 | 64 | 0 | 45 |
| adaptive | 4 | 183,333,000 | 128 | 0 | 45 |
| adaptive | 8 | 215,362,000 | 256 | 0 | 71 |
| adaptive | 16 | 293,249,000 | 512 | 0 | 213 |

This rules out a simple commit-token deadlock under pure contention.  The
remaining defect is an interaction among optimized commit ordering, the real
application transaction phases, and pthread barrier/locked atomic accesses.

## Current conclusion and next action

The basic TCC real-application results remain valid.  FIFO and adaptive TCC
must not be used for performance claims above their passing core counts.

The minimum next coding task is to add bounded liveness instrumentation:

1. expose commit owner, FIFO head, queue depth, and per-context transaction
   state as statistics/debug records;
2. sample the locked atomic address and directory state when no transaction
   commits for a configurable tick interval;
3. reproduce FIFO-LU at 8 cores and adaptive-FFT at 8 cores, then fix either a
   stale waiter/owner or an atomic-request wakeup according to that evidence;
4. rerun this full matrix before evaluating arbitration performance.

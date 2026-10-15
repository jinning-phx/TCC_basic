# TCC strict-FIFO analytic WCL experiment (2026-10-15)

## Objective

The previous strict-FIFO experiment established an empirical component bound
`max(L) <= max(Q) + max(H)`, but it did not expose the service gap between one
token release and the next grant.  This step adds that missing `P` term and
checks the FIFO latency expression:

```
WCL <= R + (N - 1) * (H + P) + H
```

where:

- `WCL = max_i L_commit,i` is the maximum per-transaction commit latency;
- `R = 1` cycle is the registered request-to-earliest-grant boundary;
- `N` is the number of participating cores, with at most one outstanding
  strict-FIFO request per core;
- `H` is the maximum grant-to-token-release hold time;
- `P` is the maximum token-release-to-next-grant gap while at least one FIFO
  waiter remains.

Application execution while the queue is empty is intentionally excluded from
`P`, because it is not arbitration service time.

## Implementation

`RubySystem` starts the service-gap timer only when a token release leaves a
non-empty strict-FIFO queue.  The next FIFO grant stops the timer and attributes
the sample to the grantee's `TCCSequencer`.  Runtime invariants require an
active timer to imply all of the following:

1. strict FIFO is enabled;
2. no core currently owns the token;
3. the waiter queue is non-empty;
4. the release tick is not in the future.

The added statistics are:

- `m_tcc_fifo_release_to_grant_cycles`;
- `m_tcc_fifo_release_to_grant_samples`;
- `m_tcc_fifo_max_release_to_grant_cycles`;
- `m_tcc_fifo_release_to_grant_distribution`.

The finite reference model also checks that empty-queue time is ignored and
that a grant before its enabling release is rejected.

## Verification before experiment

- TCC unit tests: **37/37 PASS**;
- finite phase model:
  - Basic: 683 states / 1144 transitions / PASS;
  - FIFO: 685 states / 1144 transitions / PASS;
  - Timestamp: 397 states / 686 transitions / PASS;
- incremental build: `build/X86_TCC_OPT/gem5.opt` / PASS.

## Experiment configuration

The workload and machine configuration are identical to the previous FIFO
contention matrix:

- CPU: `TimingSimpleCPU`;
- memory system: Ruby TCC strict FIFO;
- cores: 4, 8, and 16;
- 32 transactions per thread;
- 32 private cache lines written per transaction;
- expected conflicts: none;
- timeout: 5 minutes per point;
- result root: `results/tcc_fifo_service_gap_matrix_20261015`.

Command:

```sh
RESULT_ROOT=results/tcc_fifo_service_gap_matrix_20261015 \
MODES=fifo CORES="4 8 16" RUN_TIMEOUT=5m \
bash util/tcc_experiments/run_tcc_arbiter_scaling.sh

python3 util/tcc_experiments/summarize_tcc_fifo_predictability.py \
  results/tcc_fifo_service_gap_matrix_20261015
```

## Results

All 3 points exited normally, printed the application PASS marker, committed
all transactions, and recorded zero aborts.  The original performance values
are bit-for-bit unchanged, showing that the new counters do not perturb model
behavior.

| Metric | 4 cores | 8 cores | 16 cores |
|---|---:|---:|---:|
| commits | 128 | 256 | 512 |
| aborts | 0 | 0 | 0 |
| simTicks | 202,837,500 | 268,408,000 | 406,653,000 |
| observed WCL | 1,610 | 2,990 | 7,280 |
| maximum requests ahead `A_max` | 3 | 5 | 10 |
| structural limit `N-1` | 3 | 7 | 15 |
| release-to-grant samples | 47 | 182 | 446 |
| total release-to-grant cycles | 242 | 822 | 2,044 |
| average release-to-grant `P_avg` | 5.149 | 4.516 | 4.583 |
| maximum release-to-grant `P_max` | 9 | 10 | 10 |
| maximum token hold `H_max` | 1,120 | 1,220 | 1,410 |

## Bound checks

Two conservative bounds are instantiated from the measured component maxima.

The first uses the maximum number of requests actually seen ahead of any
request:

```
B_A = R + A_max * (H_max + P_max) + H_max
```

The second replaces `A_max` by its structural upper limit `N-1`:

```
B_N = R + (N - 1) * (H_max + P_max) + H_max
```

| Cores | observed WCL | `B_A` | Check | `B_N` | Check |
|---:|---:|---:|:---:|---:|:---:|
| 4 | 1,610 | 4,508 | PASS | 4,508 | PASS |
| 8 | 2,990 | 7,371 | PASS | 9,831 | PASS |
| 16 | 7,280 | 15,611 | PASS | 22,711 | PASS |

The structural assumptions also pass at every point:

- FIFO conservation: `enqueues = grants + cancellations`;
- cancellations: zero;
- maximum requests ahead: no greater than `N-1`;
- complete latency decomposition: `sum(L) = sum(Q) + sum(H)`.

## Interpretation and limitation

This experiment supplies the previously missing `P` observation and validates
the algebraic FIFO WCL structure for all measured 4/8/16-core executions.  It
does **not** yet turn the expression into an unconditional hard real-time
guarantee: `H_max` and `P_max` in this report are measured maxima, not bounds
derived solely from finite RTL parameters.

The result nevertheless identifies the next precise task.  A static bound must
be derived for:

1. `H`: collect, publish, packet serialization, acknowledgement, and release;
2. `P`: release notification, waiter wake-up, CPU retry, and registered grant.

The observed `P_max` is only 10 cycles, while `H_max` reaches 1,410 cycles, so
the token-hold path is currently the larger term.  For an RTL-oriented design,
the best next refinement is an explicit arbiter grant event/handshake with a
fixed service gap, followed by a finite bound for every token-hold phase.

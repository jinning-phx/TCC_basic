# TCC strict-FIFO 4/8/16-core contention experiment (2026-10-15)

## Purpose

This experiment isolates commit arbitration from data-conflict recovery.  Each
thread executes 32 transactions; every transaction updates 32 cache-line-sized
locations private to that thread.  Total work therefore scales with the core
count, while read/write conflicts are intentionally absent.  Any growth in
commit wait is attributable to the global commit path rather than conflict
abort/retry.

The experiment checks:

1. program correctness and normal gem5 exit;
2. FIFO admission/grant/cancellation conservation;
3. the structural `N-1` bound on requests ahead;
4. exact decomposition of commit wait into FIFO queue wait and token hold;
5. an observed component bound on maximum commit latency.

## Configuration

- gem5 binary: `build/X86_TCC_OPT/gem5.opt`
- CPU: `TimingSimpleCPU`
- memory system: Ruby TCC strict FIFO
- cores/threads: 4, 8, 16
- transactions per thread: 32
- write set: 32 private cache lines per transaction
- conflicts expected: none
- timeout: 5 minutes per point
- result root:
  `results/tcc_fifo_registered_contention_matrix_20261015`

Command:

```sh
RESULT_ROOT=results/tcc_fifo_registered_contention_matrix_20261015 \
MODES=fifo CORES="4 8 16" RUN_TIMEOUT=5m \
bash util/tcc_experiments/run_tcc_arbiter_scaling.sh
```

Checked summary generation:

```sh
python3 util/tcc_experiments/summarize_tcc_fifo_predictability.py \
  results/tcc_fifo_registered_contention_matrix_20261015
```

The generated table is
`results/tcc_fifo_registered_contention_matrix_20261015/fifo_predictability.tsv`.

## Results

All three points exited normally, printed the program PASS marker, and had zero
transaction aborts.

| Metric | 4 cores | 8 cores | 16 cores |
|---|---:|---:|---:|
| successful commits | 128 | 256 | 512 |
| simTicks | 202,837,500 | 268,408,000 | 406,653,000 |
| weak-scaling time / 4-core time | 1.000 | 1.323 | 2.005 |
| commits per million ticks | 0.631 | 0.954 | 1.259 |
| acquisition retries | 1,669 | 14,151 | 52,984 |
| retries per commit | 13.039 | 55.277 | 103.484 |
| total commit wait | 78,250 | 280,610 | 885,090 |
| average commit wait | 611.328 | 1,096.133 | 1,728.691 |
| maximum commit wait | 1,610 | 2,990 | 7,280 |
| FIFO enqueues/grants/cancels | 128/128/0 | 256/256/0 | 512/512/0 |
| average requests ahead | 0.453 | 1.363 | 1.918 |
| maximum requests ahead | 3 | 5 | 10 |
| structural limit `N-1` | 3 | 7 | 15 |
| total FIFO queue wait | 16,690 | 141,510 | 529,840 |
| average FIFO queue wait | 130.391 | 552.773 | 1,034.844 |
| maximum FIFO queue wait | 1,130 | 2,460 | 6,540 |
| queue fraction of commit wait | 21.329% | 50.429% | 59.863% |
| total token hold | 61,560 | 139,100 | 355,250 |
| average token hold | 480.938 | 543.359 | 693.848 |
| maximum token hold | 1,120 | 1,220 | 1,410 |

## Timing decomposition

For every granted attempt in this abort-free experiment, define:

- `Q_i`: FIFO admission-to-grant wait;
- `H_i`: grant-to-token-release hold time;
- `L_i`: complete commit wait measured by the existing transaction statistic.

The measured totals satisfy exactly:

```
sum(L_i) = sum(Q_i) + sum(H_i)
```

Specifically:

- 4 cores: `78,250 = 16,690 + 61,560`;
- 8 cores: `280,610 = 141,510 + 139,100`;
- 16 cores: `885,090 = 529,840 + 355,250`.

The decomposition delta is zero at every point.  This confirms that the new
queue-wait and token-hold statistics partition the complete commit wait for the
conflict-free strict-FIFO case.

The dominant term changes with scale.  At 4 cores, token hold accounts for
78.7% of commit wait.  At 8 and 16 cores, FIFO queueing becomes dominant at
50.4% and 59.9%, respectively.  The optimization priority at higher core
counts is therefore arbitration/queue service, not conflict backoff.

## Observed maximum latency

For each transaction, `L_i = Q_i + H_i`, hence the empirical maxima obey:

```
WCL_observed = max(L_i) <= max(Q_i) + max(H_i)
```

| Cores | observed WCL | `Q_max + H_max` | Check |
|---:|---:|---:|:---:|
| 4 | 1,610 | 2,250 | PASS |
| 8 | 2,990 | 3,680 | PASS |
| 16 | 7,280 | 7,950 | PASS |

This is a checked bound over the observed executions.  It is not yet a purely
analytic worst-case guarantee.

## Scalability interpretation

The experiment is weak-scaling: doubling cores also doubles total transaction
work.  Ideal time would remain constant.  Instead, 8 cores require 1.323 times
the 4-core time, and 16 cores require 2.005 times the 4-core time.  Aggregate
throughput increases from 0.631 to 1.259 commits per million ticks, only about
2.0 times for a 4.0-times increase in cores/work.  The growing FIFO wait and
retry counts explain the lost weak-scaling efficiency.

No point dynamically exercised the same-tick reorder counter.  The `(tick,
core-id)` tie-break remains covered by the finite-model unit test, not by this
workload.

## Remaining step for an analytic WCL formula

Let:

- `R = 1` cycle be the registered request/grant boundary;
- `A_i <= N-1` be requests ahead at admission;
- `H` be maximum token-hold time;
- `P` be maximum release-to-next-grant gap.

The intended analytic bound is:

```
Q_i <= R + A_i * (H + P)
L_i <= R + A_i * (H + P) + H
WCL <= R + (N-1) * (H + P) + H
```

The current experiment measures `R`, `A`, `Q`, and `H`, but does not directly
measure `P`.  Therefore the next minimum implementation task is a global
release-to-next-grant gap statistic and trace event.  After adding `P_max`, the
same 4/8/16-core matrix can test the analytic inequality without substituting
the empirical `Q_max`.

# TCC publish-path decomposition report (2026-10-16)

## Goal

The FIFO WCL experiment showed that the commit-token hold term `H` is much
larger than the release-to-next-grant term `P`.  The largest measured sub-phase
was publish, but the old statistic combined two concurrent acknowledgement
paths.  This experiment separates them without changing protocol behavior.

## Actual publish path

For a transaction with `W` written cache lines and `N` L1 controllers, the
current non-selective TCC path is:

1. `TCCSequencer` injects one `TCC_COMMIT` multicast for every written line;
2. the directory installs each line in authoritative memory and returns one
   `TCC_INSTALL_ACK` per line;
3. every L1 destination, including the submitting L1, observes each multicast
   line and returns one `TCC_COMMIT_ACK`;
4. the sequencer may linearize only after both ACK counters reach zero.

The directory and L1 paths execute concurrently, so for transaction `i`:

```
Publish_i = max(InstallTail_i, L1Tail_i)
```

For non-selective broadcast, the acknowledgement counts are:

```
InstallAcks_i = W_i
L1Acks_i      = W_i * N
```

The L1 term is not labelled "remote" because the broadcast includes the
submitting L1 and its `OwnCommit` transition also sends an acknowledgement.

## Added observability

The implementation now records:

- total, sample count, and maximum directory-install tail latency;
- total, sample count, and maximum multicast-L1 tail latency;
- maximum install and L1 ACK fanout per transaction;
- number of transactions ending on the install path, L1 path, or a tie.

Runtime invariants require each active sub-path timer to have a non-zero
pending ACK counter.  The analysis checks:

- tail counts equal the number of measured publish phases;
- combined publish time lies between the larger component total and the sum
  of both component totals;
- global maximum combined publish time equals the larger of the two component
  maxima.

The reference model includes install/L1/tie classification and rejects
negative completion times.

## Verification and configuration

- TCC tests: **39/39 PASS**;
- finite phase model: Basic, FIFO, and Timestamp all PASS;
- build: `build/X86_TCC_OPT/gem5.opt` PASS;
- CPU: `TimingSimpleCPU`;
- Ruby protocol: `TCC_OPT`, strict FIFO;
- cores: 4, 8, and 16;
- transactions per thread: 32;
- write set per transaction: 32 private cache lines;
- conflicts: none;
- result root: `results/tcc_fifo_publish_split_matrix_20261016`.

Command:

```sh
RESULT_ROOT=results/tcc_fifo_publish_split_matrix_20261016 \
MODES=fifo CORES="4 8 16" RUN_TIMEOUT=5m \
bash util/tcc_experiments/run_tcc_arbiter_scaling.sh

python3 util/tcc_experiments/summarize_tcc_fifo_predictability.py \
  results/tcc_fifo_publish_split_matrix_20261016
```

## Results

All three points passed with zero aborts.  `simTicks`, commit count, retry
count, commit wait, and observed WCL are identical to the pre-instrumentation
run, so the new counters did not perturb simulated behavior.

| Metric | 4 cores | 8 cores | 16 cores |
|---|---:|---:|---:|
| commits | 128 | 256 | 512 |
| simTicks | 202,837,500 | 268,408,000 | 406,653,000 |
| observed WCL | 1,610 | 2,990 | 7,280 |
| maximum token hold `H_max` | 1,120 | 1,220 | 1,410 |
| maximum combined publish | 746 | 846 | 1,047 |
| install ACKs/transaction | 32 | 32 | 32 |
| L1 ACKs/transaction | 128 | 256 | 512 |
| average install tail | 91.477 | 107.906 | 211.518 |
| maximum install tail | 746 | 846 | 1,047 |
| average L1 tail | 101.867 | 165.758 | 293.287 |
| maximum L1 tail | 107 | 180 | 326 |
| install-path tail count | 6 | 31 | 147 |
| L1-path tail count | 122 | 225 | 362 |
| tied tail count | 0 | 0 | 3 |

All conservation, total-envelope, and maximum-decomposition checks pass.

## Interpretation

Two distinct conclusions are required:

1. **Typical publish latency is dominated by L1 multicast.**  The L1 path
   completes last for 95.3%, 87.9%, and 70.7% of transactions at 4, 8, and 16
   cores.  Its average tail grows from 101.867 to 293.287 cycles, consistent
   with ACK fanout growing from 128 to 512.
2. **Worst observed publish latency is dominated by directory installation.**
   Its maxima are 746, 846, and 1,047 cycles, exactly matching the maximum
   combined publish latency.  At 16 cores the maximum L1 tail is only 326
   cycles, so the 1,047-cycle extreme cannot be blamed on broadcast alone.

Thus a single "network bottleneck" label would be incorrect.  L1 multicast
explains the common scaling trend, while directory/memory installation creates
the observed worst-case tail.

## Toward a static `H` bound

For a bounded write set `W`, a useful structural expression is:

```
H(W,N) <= S_packet(W)
        + C_collect(W)
        + max(D_install(W), B_l1(W,N))
        + R_release(W)
        + O_control
```

The current measurements instantiate these terms but do not yet prove their
static maxima.  A hard bound additionally needs finite service assumptions for
Ruby network queues and directory-to-memory traffic.

The next implementation priority is therefore:

1. define an explicit maximum write-set-line parameter `W_max`, independent
   of byte capacity (sparse byte stores invalidate a byte/line-size
   derivation);
2. bound or parameterize per-message network and memory service;
3. replace per-line-per-L1 ACKs with transaction-level ACK aggregation where
   appropriate, reducing the L1 return fanout from `W*N` toward `N`;
4. check the resulting design-time `H_bound` and FIFO `WCL_bound` against every
   observed transaction.

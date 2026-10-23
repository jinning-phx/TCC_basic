# TCC abort-to-restart safe-suspension microstate report

Date: 2026-10-23

## 1. Objective

The previous retry-gap decomposition showed that 97.6%--99.4% of the
abort-to-restart gap in Yada was spent waiting for TimingSimpleCPU to reach a
safe suspension point.  This stage separates that interval by the CPU
microstate that prevents immediate suspension.

This is an observational refinement only.  It does not change conflict
detection, commit arbitration, backoff, rollback, or cache/network timing.

## 2. Instrumentation

`TimingSimpleCPU::tccSuspendWaitClass()` maps the native simple-CPU status to
eight stable classes:

1. running;
2. fault retirement;
3. ITB/DTB translation;
4. I-cache request retry;
5. I-cache response/switch wait;
6. D-cache request retry;
7. D-cache response/switch wait;
8. idle/other.

When `TmRestartEvent` finds that the target thread is not yet suspended, it
samples this class once per retry event.  `TCCSequencer` accounts the exact
tick interval between samples and closes the final interval when the CPU
becomes restart-ready.

The runtime invariant is:

```text
safe_suspend_ticks == sum(safe_suspend_ticks_by_CPU_state)
```

Any mismatch increments
`m_tcc_retry_suspend_classification_violations` and terminates the simulation.

## 3. Correctness regression

Command:

```bash
RESULT_ROOT=results/tcc_retry_suspend_state_asserted_20261023 \
  bash util/tcc_experiments/run_tcc_retry_gap_deadline.sh
```

Result: 3/3 PASS.

- on-time restart: PASS;
- backoff clamp: PASS;
- watchdog negative control: PASS;
- four-phase retry-gap accounting: PASS;
- CPU-state safe-suspension accounting: PASS.

## 4. Yada configuration

- benchmark: STAMP Yada, `spiral.2`, angle 20;
- mode: strict FIFO TCC;
- cores: 4, 8, 16;
- CPU: TimingSimpleCPU;
- write buffer: 8192 bytes;
- write set: 256 lines;
- read set: 512 lines;
- one directory, SimpleMemory at 1 GiB/s;
- simple Crossbar with physical channels;
- isolated commit network and protected commit memory;
- event-driven commit;
- retry-abort bound: 2;
- same finite timing bounds as the preceding Yada retry-gap experiment.

Command:

```bash
STAMP_ROOT=/home/bxcui/gem5/benchmarks/stamp_source/stamp-gold-tcc \
OUT_ROOT=results/stamp_yada_suspend_states_20261023 \
BENCHMARKS=yada CORES='4 8 16' ... \
  bash util/tcc_experiments/stamp/run_stamp_predictable_profile.sh
```

All three application oracles and predictable-profile contracts passed.

## 5. Results

| Cores | simTicks | Commits | Aborts | Gap samples | Suspend cycles | I-cache response | D-cache response | Other classes | Max suspend |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 4 | 2,420,794,000 | 61 | 23 | 23 | 10,934 | 581 (5.31%) | 10,353 (94.69%) | 0 | 8,564 |
| 8 | 2,497,837,500 | 76 | 30 | 30 | 59,757 | 52,042 (87.09%) | 7,715 (12.91%) | 0 | 15,695 |
| 16 | 2,723,036,000 | 92 | 60 | 60 | 159,068 | 79,150 (49.76%) | 79,918 (50.24%) | 0 | 16,171 |

Across the three runs, 229,759 safe-suspension cycles were classified:

- I-cache response/switch wait: 131,773 cycles (57.35%);
- D-cache response/switch wait: 97,986 cycles (42.65%);
- running, fault, translation, I-cache retry, D-cache retry, idle/other: 0.

The new runs are behaviorally identical to the preceding runs: `simTicks`,
commit counts, abort counts, commit-wait statistics, and application oracle
results are unchanged for all 4/8/16-core points.

## 6. Interpretation

The long safe-suspension phase is not caused by transaction backoff, commit
token arbitration, TLB translation, or a rejected cache request.  The rollback
request arrives while TimingSimpleCPU already has an accepted instruction or
data-cache request in flight.  The CPU waits for that response and then uses
the existing `serviceTccSuspend()` hook before it can restore the architectural
checkpoint.

This result identifies a CPU/cache completion handshake bottleneck.  It does
not by itself prove that the cache protocol is slow: the measured interval
contains all latency below the CPU port, including cache controller, network,
directory, and memory service.

## 7. SystemC/RTL implication

The direct hardware translation should expose an explicit rollback handshake:

```text
TM unit --abort_req(tx_epoch)--> CPU
CPU: stop issuing new work; wait for accepted I/D request completion
CPU --abort_ack(drain_complete)--> TM unit
TM unit: restore checkpoint, clear speculative state, restart TSTART
```

For the drain-based implementation that matches the gem5 model, the retry-gap
bound must include:

```text
B_retry_gap = B_dispatch + B_backoff +
              max(B_ifetch_response, B_data_response, B_translation) +
              B_restore_and_restart
```

Therefore a finite end-to-end TCC bound also requires finite response bounds
from the cache/network/memory subsystem.  An alternative RTL design may add
epoch tags and cancel/squash outstanding requests, but that is a different
mechanism and requires explicit proof that late responses cannot update
architectural or transactional state.

## 8. Next minimum task

Track the outstanding request identity and lower-level service component for
the maximum I-cache and D-cache drain samples.  Then derive and check separate
`B_ifetch_response` and `B_data_response` contracts.  This connects the current
gem5 measurement to a synthesizable `abort_req/abort_ack` timing specification.


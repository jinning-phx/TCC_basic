# TCC strict-FIFO arbitration predictability report (2026-10-15)

## Objective

The previous FIFO arbiter appended a context on the first call to
`RubySystem::tccAcquireCommit()`.  Two requests issued in the same simulated
tick were therefore ordered by C++ event invocation order.  That behavior was
functional, but it was not an explicit hardware arbitration rule and could not
be translated directly into a registered SystemC/RTL arbiter.

This change gives strict FIFO an RTL-facing admission ticket and exposes the
queue and token-hold components needed for timing analysis.

## Hardware-facing rule

For a request sampled in cycle `t`, the ticket is:

```
(enqueue_tick, context_id)
```

Tickets are ordered lexicographically.  Requests from an earlier cycle win;
requests from the same cycle are ordered by ascending context/core ID.  A new
request cannot receive the token until the following Ruby clock edge:

```
grant_ready_tick = clockEdge(1 cycle)
grant_tick >= grant_ready_tick
```

The implementation consequently models a registered request/grant boundary:
cycle `t` samples and sorts requests; cycle `t+1` is the earliest grant.  With
at most one outstanding request per context, the number of requests ahead at
admission is bounded by `N-1` for `N` contexts.

## Implementation

- `RubySystem` stores `{contextId, enqueueTick, grantReadyTick}` per waiter.
- Strict FIFO insertion is sorted by `(enqueueTick, contextId)`.
- Queue/set size, uniqueness, registration, ordering, and grant monotonicity
  are checked with runtime invariants.
- FIFO cancellation explicitly notifies the owning `TCCSequencer`.
- Adaptive arbitration keeps its existing behavior while using the same queue
  record type; it does not adopt the strict-FIFO one-cycle rule.
- `TCCSequencer` tracks queue admission/grant/cancel state and token ownership
  duration, and checks local FIFO state against global `RubySystem` state.

New statistics are:

- `m_tcc_fifo_enqueues`
- `m_tcc_fifo_grants`
- `m_tcc_fifo_cancellations`
- `m_tcc_fifo_same_tick_reorders`
- `m_tcc_fifo_requests_ahead`
- `m_tcc_fifo_max_requests_ahead`
- `m_tcc_fifo_queue_wait_cycles`
- `m_tcc_fifo_max_queue_wait_cycles`
- `m_tcc_token_hold_cycles`
- `m_tcc_max_token_hold_cycles`
- `m_tcc_token_hold_transactions`
- queue-depth, queue-wait, and token-hold distributions

`run_stamp_all_basic.sh` exports these fields.  The primary conservation check
is:

```
fifo_enqueues = fifo_grants + fifo_cancellations
```

Token-hold samples count granted transaction attempts, including attempts that
later abort, so they need not equal successful commits.

## Verification results

### Finite model and unit tests

Command:

```sh
python3 -m unittest discover -s util/tcc_verify -p 'test_*.py' -v
```

Result: **34/34 PASS**.  Three new checks cover:

1. same-tick requests are ordered by core ID;
2. a request cannot be granted in its sampling cycle;
3. a context cannot have duplicate outstanding FIFO requests.

### Build

Command:

```sh
scons build/X86_TCC_OPT/gem5.opt -j4
```

Result: **PASS**.  This compiled the complete `RubySystem` and
`TCCSequencer`, including Basic, Adaptive, FIFO, and Timestamp C++ branches,
into the strict-FIFO binary.

An additional full rebuild of `X86_TCC` and `X86_TCC_ADAPT` was started, but
stopped after 41 minutes while still rebuilding the Basic target.  Their old
binaries were not used as evidence for this change.  A later build-machine or
cache-enabled run should close this non-FIFO regression item.

### STAMP Intruder smoke test

Configuration:

- benchmark: STAMP Intruder
- mode: strict FIFO
- cores: 4
- CPU: TimingSimpleCPU
- strict commit boundary: enabled
- output: `results/stamp_fifo_registered_smoke_20261015/intruder_fifo_p4`

Result: **PASS**, simulator exit status 0, application oracle
`found=6, attacks=6`.

Key data:

| Metric | Value |
|---|---:|
| simTicks | 683,528,500 |
| committed transactions | 52 |
| aborted attempts | 14 |
| FIFO enqueues | 56 |
| FIFO grants | 54 |
| FIFO cancellations | 2 |
| FIFO queue-wait cycles | 190 |
| maximum FIFO queue wait | 117 cycles |
| token-hold cycles | 7,733 |
| token-hold samples | 54 |
| average token hold | 143.204 cycles |
| maximum token hold | 294 cycles |

The conservation relation holds: `56 = 54 + 2`.  Grants exceed commits by two
because two attempts obtained the token and later aborted.

### Four-core arbitration contention test

Configuration:

- program: `tests/tm/tcc_arbiter_pthread_v25`
- mode: strict FIFO
- cores/threads: 4
- transactions: 32 per thread, 128 total
- write set: 32 private cache lines per transaction
- output: `results/tcc_fifo_registered_contention_20261015/fifo_p4`

Result: **PASS**, 128 commits, 0 aborts, and 0 program errors.

| Metric | Value |
|---|---:|
| simTicks | 202,837,500 |
| commit acquisition retries | 1,669 |
| total commit wait | 78,250 cycles |
| FIFO enqueues/grants/cancellations | 128 / 128 / 0 |
| summed requests ahead | 58 |
| maximum requests ahead | 3 |
| FIFO queue-wait cycles | 16,690 |
| maximum FIFO queue wait | 1,130 cycles |
| token-hold cycles | 61,560 |
| average token hold | 480.938 cycles |
| maximum token hold | 1,120 cycles |

For four cores, the observed maximum requests ahead is 3, matching the
`N-1` structural bound.  The workload did not naturally produce same-tick
reordering (`fifo_same_tick_reorders=0`); the tie-break branch is therefore
proved by the finite-model test, not claimed as dynamically covered here.

## Interpretation and limitations

This stage makes FIFO request ordering deterministic and implementable as a
registered arbiter.  It does **not** by itself prove a complete transaction
worst-case latency.  FIFO queue wait covers only admission-to-grant time;
transaction WCL must additionally include the target transaction's token-hold
time, commit packet serialization, collect/publish/release waits, conflict
recovery, and any retry policy.

The next minimum step is to add the new fields to a 4/8/16-core contention
matrix and evaluate the bound with separate queue-wait and token-hold terms.
After that, complete cached builds and smoke tests for Basic and Adaptive to
close the cross-mode regression item.

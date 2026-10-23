# TCC abort-drain response-bound report

Date: 2026-10-23

## 1. Goal

Convert the previously observed TimingSimpleCPU safe-suspension bottleneck into
explicit timing contracts suitable for a later SystemC/RTL
`abort_req/abort_ack` interface.

Two independent configuration contracts were added:

- `B_ifetch_response`: maximum abort-time wait for an accepted instruction
  request to return;
- `B_data_response`: maximum abort-time wait for an accepted data request to
  return.

These are timing checks, not cancellation mechanisms.  The current gem5 model
continues to drain the accepted request before acknowledging safe suspension.

## 2. Implementation

New options:

```text
--tcc-abort-drain-bound-check
--tcc-bound-ifetch-response-cycles=N
--tcc-bound-data-response-cycles=N
```

New statistics:

```text
m_tcc_configured_ifetch_response_bound_cycles
m_tcc_configured_data_response_bound_cycles
m_tcc_abort_ifetch_response_bound_checks
m_tcc_abort_ifetch_response_bound_violations
m_tcc_max_abort_ifetch_response_cycles
m_tcc_abort_data_response_bound_checks
m_tcc_abort_data_response_bound_violations
m_tcc_max_abort_data_response_cycles
m_tcc_abort_drain_uncovered_gaps
m_tcc_abort_drain_uncovered_cycles
```

For every restartable abort, the checker uses the exact CPU-state interval
accounting from the previous stage.  I-cache and D-cache response intervals
are compared with their respective bound.  Any translation, request-retry,
fault, running, or unknown interval is reported as uncovered rather than being
silently charged to an I/D response bound.

## 3. Regression tests

The existing three retry-gap microbenchmarks were extended to instantiate the
new contracts and assert:

- zero I-fetch response violations;
- zero data-response violations;
- zero uncovered drain gaps;
- exact safe-suspension state accounting.

Result: 3/3 PASS.

## 4. Bound derivation run

Configuration: the same strict FIFO Yada setup as the preceding experiment,
with 4/8/16 cores and initially generous 32,768-cycle response bounds.

| Cores | I-fetch checks | Max I-fetch response | Data checks | Max data response | Uncovered gaps/cycles |
|---:|---:|---:|---:|---:|---:|
| 4 | 2 | 572 | 3 | 8,564 | 0 / 0 |
| 8 | 8 | 15,695 | 7 | 1,654 | 0 / 0 |
| 16 | 16 | 15,935 | 17 | 16,171 | 0 / 0 |

Across these runs, the largest observed response drain was 16,171 cycles.
The next power-of-two candidate contract is therefore:

```text
B_ifetch_response = 16,384 cycles
B_data_response   = 16,384 cycles
```

## 5. Tight-bound validation

The complete Yada 4/8/16-core matrix was rerun with both bounds set to 16,384
cycles.

| Cores | Application oracle | Timing contract | I violations | Data violations | Uncovered |
|---:|---|---|---:|---:|---:|
| 4 | PASS | PASS | 0 | 0 | 0 |
| 8 | PASS | PASS | 0 | 0 | 0 |
| 16 | PASS | PASS | 0 | 0 | 0 |

The runs preserve the preceding `simTicks`, commit counts, and abort counts.
The checker therefore observes timing without changing transaction behavior.

## 6. Negative control

Yada/4-core was rerun with both response bounds deliberately set to one cycle.

```text
application oracle: PASS
predictable timing contract: FAIL
I-fetch checks/violations: 2/2
data checks/violations: 3/3
uncovered gaps: 0
```

This negative control demonstrates that functional correctness and timing
predictability are independently checked.  A correct final mesh does not hide
an invalid response-time claim.

## 7. RTL interpretation

For a drain-based implementation matching the current gem5 behavior:

```text
abort_req
  -> block new instruction/data issue
  -> wait for the accepted CPU-port request to complete
  -> abort_ack
  -> restore checkpoint and restart
```

Because TimingSimpleCPU exposes one mutually exclusive execution status at a
time and services the pending suspension immediately after the response, the
observed CPU-side drain contract is:

```text
B_safe_suspend <= max(B_ifetch_response, B_data_response)
```

The 16,384-cycle values are experimentally validated bounds for the stated
Yada configuration, not yet universal analytic WCET bounds.  A synthesizable
hard bound still requires decomposition of each response through L1,
controller queues, interconnect, directory, and memory, with a finite bound
for every lower-level arbitration point.

## 8. Next task

Instrument the maximum I-fetch and data-response samples below the CPU port to
attribute their latency to L1 hit/miss handling, Ruby controller/network, and
memory service.  Then replace the empirical 16,384-cycle contracts with a
composed bound derived from lower-level service guarantees.

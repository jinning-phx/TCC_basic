# TCC pre-token partial-line reprepare validation (2026-10-17)

## Purpose

Validate the safety case that was not deterministically covered by the
previous microbenchmarks:

1. a transaction buffers only part of a cache line;
2. its complete commit-line snapshot is prepared before arbitration;
3. a non-transactional core then writes a different byte range of that line;
4. the transaction must detect the stale baseline before token grant, rebuild
   the full-line snapshot, and commit without losing either write.

The required oracle is:

- exactly one transaction commit;
- zero transaction aborts;
- exactly one prepared-snapshot rebuild;
- final memory contains both the ordinary writer's word and the
  transaction's word.

## Verification-only control

`TCCSequencer` now has the default-zero parameter
`tcc_test_pretoken_delay_cycles`.  When enabled together with event-driven
commit, the first successful snapshot preparation of a transaction is paused
once before it can request arbitration.  A one-shot event releases the pause
and wakes the sleeping `TCOMMIT` context.

The microbenchmark observes this pause through `M5OP_RESERVED1`, a gem5 user
pseudo-op slot.  This is intentionally not added to the public TCC programming
interface.  The query is read-only and production runs leave the delay at its
default value of zero.

## Test

Source:

`tests/tm/tcc_pretoken_partial_reprepare.c`

The parent on context 0 starts a transaction and buffers
`shared_line.transaction_word = 0xbbbb`.  The child on context 1 waits until
the prepared-before-token pause is active, then performs the ordinary store
`shared_line.ordinary_word = 0xaaaa`.  At the end, the parent requires both
values to be present.

FIFO command:

```text
build/X86_TCC_OPT/gem5.opt --debug-flags=RubySequencer \
  -d results/tcc_pretoken_partial_reprepare_20261017/fifo_opt_p2 \
  configs/deprecated/example/se.py --ruby \
  --cpu-type=TimingSimpleCPU --num-cpus=2 \
  --tcc-strict-commit-boundary \
  --tcc-test-pretoken-delay-cycles=5000 \
  --cmd=tests/tm/tcc_pretoken_partial_reprepare_v25
```

## Observed event order

The Ruby trace establishes the intended interval rather than inferring it from
guest delays:

| Tick | Event |
| ---: | --- |
| 282000 | context 0 first `PREP_READY` |
| 282000 | context 0 `PRETOKEN_TEST_PAUSE` |
| 580000 | context 1 ordinary store to bytes 12288--12295 |
| 2782000 | context 0 `PRETOKEN_TEST_RELEASE` |
| 2782000 | context 0 second `PREP_READY` after version revalidation |
| 2782000 | FIFO enqueue |
| 2782500 | FIFO grant |
| 2787000 | commit-data collection starts |

The ordinary write therefore occurs after the first full-line snapshot and
before both FIFO admission and token grant.  Commit data is not sent until
after the second snapshot.

## Results

The main FIFO run printed:

```text
PASS: stale partial-line snapshot was rebuilt before token grant
```

Key context-0 statistics were:

| Statistic | Value |
| --- | ---: |
| `m_tm_commits` | 1 |
| `m_tm_aborts` | 0 |
| `m_tcc_commit_data_reprepares` | 1 |
| `m_tcc_test_pretoken_delay_activations` | 1 |
| `m_tcc_fifo_enqueues` | 1 |
| `m_tcc_fifo_grants` | 1 |
| `m_tcc_fifo_cancellations` | 0 |
| `simTicks` | 3,477,000 |

Two additional FIFO repetitions produced the identical six-value oracle
`1,0,1,1,1,1` for commit, abort, reprepare, gate, enqueue, and grant.
The Basic TCC build also passed with commit 1, abort 0, and reprepare 1.

## Default-path regressions

The verification delay was omitted, so its configured value was zero.

| Test | Result | Commits | Aborts | Gate activations |
| --- | --- | ---: | ---: | ---: |
| `tcc_blocking_commit_boundary_v25` | PASS | 1 | 0 | 0 |
| `tcc_empty_commit_v25` | PASS | 2 | 0 | 0 |

This confirms that the new control is inactive on normal configurations and
does not change empty-commit or blocking-commit behavior.

## Conclusion and scope

The test proves the targeted safety property: a partial-line transaction does
not publish a full-line image built from a stale committed baseline when an
ordinary store changes an untouched byte range before token grant.  The
version mismatch forces a rebuild, and the final commit preserves both
writers without an unnecessary transaction abort.

This is a deterministic correctness test, not a performance result.  The
artificial pause is verification-only and must not be included in production
latency measurements.  It also does not by itself bound pre-admission latency;
the next timing task remains to define and validate an explicit bound or a
documented exclusion for pre-token snapshot preparation.

# Bounded commit-data preparation report (2026-10-18)

## 1. Objective

The strict-FIFO end-to-end checker measures admission-to-terminal latency as

```text
WCL_fifo_e2e <= (N - 1) * (H + G) + A + H
```

where `A` includes commit-snapshot preparation before the idle FIFO head can
receive the token.  The previous implementation detected an `A` violation,
but a partial-line snapshot invalidated repeatedly by external writes could
be rebuilt indefinitely.  This work bounds the number of failed preparation
attempts without allowing partially published transactions.

## 2. Implemented policy

Two opt-in parameters were added to `TCCSequencer`:

- `tcc_bounded_commit_prepare`: enables finite preparation retries;
- `tcc_commit_prepare_retry_budget`: number of failed preparation attempts
  tolerated by one transaction attempt.

Budget zero therefore means that the first failed preparation attempt aborts.
The default remains disabled, preserving prior Basic, FIFO, and Adaptive
behavior.  FIFO end-to-end WCL checking now rejects a configuration unless
the finite policy is enabled.

Every failure is recorded before commit-data collection starts.  Covered
causes are:

1. an already prepared snapshot became stale;
2. another owner still controls the commit-data path;
3. a partial-line baseline could not be read stably;
4. the global commit sequence changed while the snapshot was built;
5. a baseline line version changed during the build.

If the failure count exceeds the configured budget,
`recordCommitPrepareFailure()` calls `tmAbort(true)`.  The existing
architectural restart path restores the checkpoint and retries.  The guard
that forbids abort after `m_commit_data_sent` ensures the budget cannot create
a partially committed transaction.

## 3. Code and statistics

| Area | Evidence |
| --- | --- |
| gem5 parameters | `src/mem/ruby/system/Sequencer.py` |
| command-line wiring | `configs/ruby/TCC.py` |
| policy state and statistics | `src/mem/ruby/system/TCCSequencer.hh` |
| failure accounting and abort | `TCCSequencer::recordCommitPrepareFailure()` |
| failure sites | `TCCSequencer::prepareCommitData()` |
| deterministic test | `tests/tm/tcc_pretoken_partial_reprepare.c` |
| one-command regression | `util/tcc_experiments/run_tcc_bounded_commit_prepare.sh` |

New statistics:

- `m_tcc_commit_prepare_failures`;
- `m_tcc_max_commit_prepare_failures_per_transaction`;
- `m_tcc_commit_prepare_budget_aborts`.

The trace adds `PREP_RETRY` and `PREP_BUDGET_ABORT`, including failure reason,
failure number, and configured budget.

## 4. Directed positive and negative controls

The existing deterministic two-core partial-line test was reused.  Context 0
buffers one word, prepares a complete cache-line snapshot, and pauses before
token acquisition.  Context 1 writes another word in the same line, forcing
the prepared baseline to become stale.  The final oracle requires both words
to survive.

Reproduction:

```sh
GEM5_ROOT=/home/bxcui/gem5/gem5_v25_tcc \
RESULT_ROOT=/home/bxcui/gem5/gem5_v25_tcc/results/reproduce_bounded_prepare \
    util/tcc_experiments/run_tcc_bounded_commit_prepare.sh
```

| Case | Budget | Begins | Commits | Aborts | Prepare failures | Budget aborts | Final memory |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| allow one failure | 1 | 1 | 1 | 0 | 1 | 0 | PASS |
| allow no failure | 0 | 2 | 1 | 1 | 1 | 1 | PASS |

In the zero-budget case, the trace order was `PREP_RETRY` for transaction 1,
`PREP_BUDGET_ABORT`, conflict abort, transaction 2 restart, and successful
commit.  This is a positive activation test for the new abort path, not just
an absence-of-error test.

## 5. FIFO end-to-end regression

The 4/8/16-core no-conflict FIFO matrix was rerun with event-driven wakeup,
finite preparation enabled, and retry budget one.

| Cores | Commits | Aborts | Max measured E2E | Configured bound | H/G/A/E2E violations | Prepare failures / budget aborts |
| ---: | ---: | ---: | ---: | ---: | --- | ---: |
| 4 | 128 | 0 | 1,489 | 15,312 | 0/0/0/0 | 0 / 0 |
| 8 | 256 | 0 | 2,913 | 30,624 | 0/0/0/0 | 0 / 0 |
| 16 | 512 | 0 | 6,687 | 75,584 | 0/0/0/0 | 0 / 0 |

All 896 commits were covered by the end-to-end checker.  FIFO conservation
and application output passed at every point; no overflow, ordered,
pre-admission, verification-gate, or abort exclusion was used.

## 6. Build and default-path regression

`X86_TCC`, `X86_TCC_OPT`, and `X86_TCC_ADAPT` all built successfully after
the parameter change.  `tcc_empty_commit_v25` passed on each build with two
commits, zero aborts, zero preparation failures, and zero budget aborts.  The
new mechanism is therefore opt-in and does not alter the default path.  An
intentional configuration negative control enabled FIFO end-to-end WCL
checking without the finite preparation policy; construction failed with the
required diagnostic, confirming that the checker cannot silently run with an
unbounded reprepare count.

## 7. Conclusion and remaining bound gap

This change closes the unbounded *multiplicity* of commit-snapshot preparation
failures: one transaction attempt can no longer rebuild indefinitely when the
finite policy is enabled.  It also proves that exhausting the budget aborts
before publication and that checkpoint-based restart preserves the final
memory result.

It does not yet derive an absolute cycle bound for one preparation attempt.
Functional baseline acquisition, owner release, and Ruby/network response
latencies still need independently justified bounds.  Thus `A` is now backed
by a finite retry count plus a runtime cycle checker, but remains conditional
on the per-attempt timing assumptions.  The next real-time task is to replace
those assumptions with explicit bounded service rules or hardware-facing
latency contracts.

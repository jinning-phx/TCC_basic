# Enforced logical retry-abort bound

Date: 2026-10-19

## 1. Outcome

The gem5 TCC model now has an optional mechanism that acts on the previously
verified logical retry-abort counter.  Once a logical transaction has consumed
its configured allowance `R`, the next attempt acquires the global strict-FIFO
commit token before its first transactional load/store and retains the token
through commit.  Other transactional commits therefore cannot invalidate the
recovering attempt's read set.

This changes execution rather than only recording a statistic.  The original
checker remains enabled as an independent oracle: an enforcement failure would
still increment `m_tcc_retry_abort_bound_violations`.

## 2. State and execution path

User-visible configuration:

```text
--tcc-retry-abort-bound-check
--tcc-bound-retry-aborts=<R>
--tcc-enforce-retry-abort-bound
--tcc-strict-commit-boundary
```

The option is declared in `configs/ruby/TCC.py`, passed through
`src/mem/ruby/system/Sequencer.py`, and consumed by `TCCSequencer`.

For a logical transaction with `retry_aborts >= R`:

```text
tmBegin
  -> mark retry-bound recovery attempt
first transactional load/store
  -> acquireForRetryBoundRecovery
  -> strict-FIFO token request
  -> BufferFull while token is unavailable
  -> RubySystem::notifyTCCWaiters on token-state change
  -> TCCSequencer::tccRetryOverflowRequest
  -> CPU request retry
  -> execute while retaining token
tmCommit
  -> publish final write set
  -> commit and release token
```

Capacity-overflow serialization and retry-bound recovery use separate state and
statistics.  They share only the normal Ruby wakeup/retry callback.  State
invariants require recovery waiting to imply an active recovery attempt without
token ownership, and require recovery ownership to agree with global token
ownership.

## 3. Why early token acquisition enforces the modeled bound

Under the assumptions below, a recovery attempt cannot receive another remote
transactional commit while it executes, because every transactional publisher
must own the same token.  Hence the recovery attempt cannot incur another
modeled transactional RAW violation and must either commit or encounter an
excluded event.

The enforced property is:

```text
logical conflict/deadline retry_aborts <= R
```

Assumptions:

- strict-FIFO commit arbitration and eventual service of the current owner;
- each transactional publisher obeys the global token;
- no nontransactional/DMA writer modifies the recovery read set;
- no explicit software abort, interrupt policy, capacity failure, or fatal
  exception terminates the recovery attempt;
- the transaction itself eventually reaches `tmCommit`.

This is a retry-count guarantee in the modeled scope.  It is not yet a
wall-clock WCRT result: early-token acquisition wait and transaction execution
time also need finite timing bounds.

## 4. Reproduction

```bash
RESULT_ROOT=results/tcc_retry_abort_bound_enforcement_final \
bash util/tcc_experiments/run_tcc_retry_abort_bound_enforcement.sh
```

All cases use gem5 25.1.0.1, `TimingSimpleCPU`, Ruby `X86_TCC_OPT`, strict
transaction boundaries, event-driven commit, and strict FIFO arbitration.

| Case | Cores | R | Trigger | Begins | Commits | Aborts | Recovery commits | Bound violations | Result |
|---|---:|---:|---|---:|---:|---:|---:|---:|---|
| conflict recovery | 2 | 1 | repeated-read RAW violation | 3 | 2 | 1 | 1 | 0 | PASS |
| deadline recovery | 3 | 1 | forced FIFO `G` deadline | 97 | 96 | 1 | 1 | 0 | PASS |
| immediate serialization | 3 | 0 | all first attempts | 96 | 96 | 0 | 96 | 0 | PASS |

For conflict recovery, the recovering request stalled once while the token was
busy, was woken, acquired the token, and committed.  This specifically tests
the previously missing wakeup edge.  For `R=0`, all 96 transactions activated
recovery, all 96 acquired the token early, and all 96 committed without an
abort.  No case was counted as capacity-overflow serialization.

## 5. Evidence statistics

```text
m_tcc_retry_bound_recovery_activations
m_tcc_retry_bound_recovery_acquisitions
m_tcc_retry_bound_recovery_acquire_stalls
m_tcc_retry_bound_recovery_commits
m_tcc_retry_bound_recovery_aborts
m_tcc_retry_bound_recovery_post_acquire_aborts
m_tcc_retry_abort_bound_violations
m_tcc_overflow_serialized_transactions
```

The last two are important negative evidence: the independent oracle reports
zero excess retries, while the capacity-overflow counter remains zero.

## 6. Remaining work

The next time-predictability step is to bound the two new terms introduced by
early serialization:

```text
recovery latency = early-token acquisition wait
                 + bounded transaction execution
                 + bounded commit service
```

That requires a recovery-admission timing bound and either a bounded
transaction-length contract or a preemptible/terminal policy.  Real STAMP
workloads should then quantify how often recovery activates and the performance
cost of holding the token during execution.

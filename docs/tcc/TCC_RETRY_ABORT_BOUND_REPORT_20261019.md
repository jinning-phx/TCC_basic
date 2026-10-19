# Logical-transaction retry-abort bound checker

Date: 2026-10-19

## 1. Scope and conclusion

The TCC model now has a single logical-transaction retry episode spanning
automatic restart.  Both data-conflict aborts and enforced timing-deadline
aborts contribute to the same retry count.  A configurable checker compares
every restartable abort against a bound `R` and records the first violation in
each episode.

This is an observation and verification layer.  It does **not** yet enforce
finite completion: a violation is reported, then the architecturally correct
restart continues.  The next implementation step is to connect the threshold
to an exclusive recovery or terminal-failure policy.

## 2. Logical episode definition

An episode begins with an ordinary transaction attempt and remains live across
these automatic rollback causes:

- read/write-set conflict abort;
- FIFO `A` or `G` runtime-deadline abort.

The count is reset only when the logical transaction commits, or when an
explicit abort/restart request censors the measured episode.  `tmBegin()` and
`clearTransaction()` deliberately do not erase it during automatic
conflict/deadline restart.

For one episode:

```text
retry_aborts = conflict_aborts + deadline_aborts
violation    = retry_aborts > R
```

Only the first excess in an episode increments the violation counter.  This
keeps the statistic equal to violating logical transactions rather than the
number of excess attempts.

## 3. Configuration and evidence points

User-visible options:

```text
--tcc-retry-abort-bound-check
--tcc-bound-retry-aborts=<R>
```

Configuration flows through `configs/ruby/TCC.py` and
`src/mem/ruby/system/Sequencer.py` into `TCCSequencer`.  The state transition
hooks are:

- `recordRestartableAbort()` on conflict/deadline rollback;
- `finishRetryEpisode(true)` on successful commit;
- `finishRetryEpisode(false)` on an explicit abort/restart request;
- `validateTransactionState()` for the class-sum and violation invariants.

Main statistics:

```text
m_tcc_configured_retry_abort_bound
m_tcc_retry_abort_bound_checks
m_tcc_retry_abort_bound_violations
m_tcc_retry_abort_conflict_checks
m_tcc_retry_abort_deadline_checks
m_tcc_max_retry_aborts_in_episode
m_tcc_commits_after_retry
m_tcc_retry_episodes_censored
```

## 4. Reproduction and results

Command:

```bash
RESULT_ROOT=results/tcc_retry_abort_bound_final \
bash util/tcc_experiments/run_tcc_retry_abort_bound.sh
```

All cases use `TimingSimpleCPU`, Ruby, strict commit boundaries, event-driven
commit, and `X86_TCC_OPT`.

| Case | Cores | Cause | R | Begins | Commits | Aborts | Checks | Violations | Result |
|---|---:|---|---:|---:|---:|---:|---:|---:|---|
| deadline positive | 3 | FIFO G deadline | 1 | 97 | 96 | 1 | 1 | 0 | PASS |
| deadline negative | 3 | FIFO G deadline | 0 | 97 | 96 | 1 | 1 | 1 | PASS |
| conflict positive | 2 | repeated-read conflict | 1 | 3 | 2 | 1 | 1 | 0 | PASS |

In all three cases, the maximum retry count is one, exactly one transaction
commits after retry, and no episode is censored.  The negative control still
finishes with correct application output while producing exactly one checker
violation.  Therefore the checker is sensitive to an intentionally false
bound instead of passing vacuously.

## 5. What this proves and does not prove

The tests prove that:

- conflict and timing-policy rollback paths feed one shared oracle;
- the state survives automatic restart and is cleared by final commit;
- `R=1` accepts one rollback, while `R=0` detects it;
- checking does not corrupt rollback or final program state.

They do not prove that every transaction completes within `R` aborts.  The
current retry-priority mechanism is a bounded deferral optimization, not a
terminal progress guarantee.  A complete guarantee requires a policy that,
after a threshold, either serializes the recovering logical transaction until
commit or terminates it with an architecturally specified failure.

# TCC ordinary execution deadline report

Date: 2026-10-21

Repository: `gem5_v25_tcc`

Branch: `tcc-v25-migration`

## Objective

The previous accounting stage decomposed one ordinary transaction attempt as

```text
A_attempt = A_exec + A_terminal
```

This stage turns `A_exec`, from TSTART to the first TCOMMIT or another
terminal request, into a runtime-controlled budget. It does not claim that
`A_terminal`, the complete ordinary attempt, or wall-clock WCRT is already
bounded.

## Implementation

The sequencer exposes two configuration parameters:

- `tcc_enforce_logical_execution_deadline`;
- `tcc_bound_logical_execution_cycles`.

At each ordinary TSTART, the sequencer records the transaction serial,
generation, start tick, and schedules a watchdog for `bound + 1` cycles. A
generation mismatch makes a retired event stale rather than allowing it to
affect a later transaction. The first on-time TCOMMIT retires the watchdog. A
late TCOMMIT, restartable abort boundary, or watchdog event records one
deadline abort and reuses the existing CPU checkpoint rollback path.

The deadline is not armed for serialized retry-bound recovery. Otherwise an
expired ordinary budget would create an unbounded timeout loop. After `R`
restartable aborts, existing enforcement enters a token-protected recovery,
whose four phases are checked independently.

Two boundary rules are explicit:

1. a plain program-requested TMABORT cancels its watchdog and discards its
   checkpoint; it is never silently converted into an automatic retry;
2. an empty recovery transaction has no first data access, so it acquires the
   recovery token at its first TCOMMIT boundary. Non-empty recovery continues
   to acquire before its first transactional data access.

## State and statistics

The new state is an armed bit, generation, and start tick. Important
statistics are:

- `m_tcc_logical_execution_deadline_arms`;
- `m_tcc_logical_execution_deadline_met_commits`;
- `m_tcc_logical_execution_deadline_cancellations`;
- `m_tcc_logical_execution_deadline_aborts`;
- event and synchronous abort subtotals;
- stale-event count;
- recovery exclusions;
- maximum elapsed cycles at a deadline abort.

Configuration validation requires logical-response checking and retry-bound
recovery, rejects a nonzero budget when enforcement is disabled, and rejects
an execution budget larger than the configured complete-attempt budget.

## Focused verification

Run:

```sh
cd /home/bxcui/gem5/gem5_v25_tcc/util/tcc_experiments
./run_tcc_execution_deadline.sh
```

The matrix contains five cases.

| Case | Purpose | Required result |
|---|---|---|
| `on_time` | normal retirement | 2 commits, 2 arms, 2 met, 0 aborts |
| `watchdog_recovery` | active timeout and rollback | 1 deadline abort, 1 recovery acquisition, correct final RMW value |
| `empty_recovery` | empty recovery serialization | 1 deadline abort, 1 recovery acquisition, 1 commit |
| `conflict_cancellation` | interaction with RAW conflict | 1 conflict abort, 1 deadline cancellation, 0 deadline aborts |
| `explicit_abort` | caller-contract boundary | 1 explicit abort, 1 cancellation, 0 deadline aborts |

The active negative case uses `tcc_transactional_rmw_v25` with a two-cycle
budget. It produces exactly one event-driven deadline abort. The retry limit
then activates serialized recovery, which acquires the token, recomputes the
transaction, commits once, and prints
`PASS: transactional RMW remained private until commit`.

The immediate-commit test is used only as the on-time case. Its application
oracle intentionally rejects any first TCOMMIT returning zero, so it is not a
valid negative oracle for a mechanism whose purpose is to abort and retry.

The focused script completed `5/5 PASS`. Adjacent regressions also completed:
ordinary-attempt phase accounting `6/6`, retry-gap deadline `3/3`, and
retry-recovery timing `3/3`. Basic, optimized, and adaptive TCC build targets
all compiled successfully.

## Result and remaining gap

The focused matrix demonstrates that the budget changes execution rather than
only incrementing a statistic: a watchdog causes a real abort, CPU checkpoint
rollback, serialized retry, and correct final memory. It also demonstrates
that competing terminal causes retire exactly one watchdog.

The composed model is now:

```text
L_logical <= R * (A_exec + A_terminal + G_restart)
             + (P_pre-token + W_token + E_protected + C_commit)
```

`A_exec` and the programmable backoff portion of `G_restart` have runtime
controls. `A_terminal` is still observational. The next minimal step is to
split `A_terminal` by commit/abort subphase, identify its largest uncontrolled
component, and add one actuator without weakening FIFO fairness or recovery
semantics.

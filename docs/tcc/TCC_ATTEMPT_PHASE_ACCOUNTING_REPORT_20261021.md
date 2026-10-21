# TCC ordinary-attempt phase accounting

## Scope

This stage decomposes the ordinary-attempt term `A` in the logical response
bound without changing TCC execution behavior:

```text
L_logical <= R * (A + G) + (P + W + E + C)
A = A_exec + A_terminal
```

`A_exec` starts at TSTART and ends at the first TCOMMIT request. If an abort
arrives before TCOMMIT, the abort is the end of `A_exec` and `A_terminal` is
zero. `A_terminal` starts at the first TCOMMIT request and ends at commit or
abort. The implementation checks the exact tick identity
`A_exec + A_terminal == A` for every ordinary attempt measured by the existing
logical-response checker.

Serialized recovery attempts remain excluded from `A`; they retain the
existing `P/W/E/C` decomposition. This prevents double counting in the
logical response formula.

## Code path

- `TCCSequencer::tmBegin()` records `m_begin_tick` at TSTART.
- The first `TCCSequencer::tmCommit()` records `m_commit_attempt_tick`.
- `TCCSequencer::recordLogicalResponseAbort()` records an ordinary failed
  attempt before the abort-to-restart gap begins.
- `TCCSequencer::finishLogicalResponseCommit()` records the final successful
  ordinary attempt, unless the attempt is serialized recovery.
- `TCCSequencer::recordLogicalAttemptPhases()` performs the decomposition,
  exact accounting check, statistics update, blocker classification, and
  `TCC_ATTEMPT_PHASE` trace emission.

## Blocker taxonomy

The exported class code is stable and describes the state observed when an
ordinary attempt terminates. It is diagnostic metadata, not a new protocol
state.

| Code | Class | Meaning |
| ---: | --- | --- |
| 0 | None | successful commit/no abort blocker |
| 1 | Conflict | TCC read-set violation/conflict |
| 2 | Outstanding request | Ruby request drain was incomplete |
| 3 | Execution | non-conflict abort before first TCOMMIT |
| 4 | Timestamp order | waiting for timestamp commit order |
| 5 | Conflict deferral | conflict-aware commit deferral |
| 6 | Retry priority | bounded retry-priority deferral |
| 7 | Commit arbitration | FIFO/token owner or queue wait |
| 8 | Data source | private commit-data preparation/owner wait |
| 9 | Packet/network | commit-packet or network readiness wait |
| 10 | Other deadline | deadline abort without a narrower live blocker |
| 11 | Other terminal | unclassified post-TCOMMIT abort |

For classes 6 and 7, the maximum-terminal sample also exports the blocker core
as `context_plus_one` (zero means unavailable) and the blocker transaction
serial when known.

## Statistics

The principal new statistics are:

- `m_tcc_logical_attempt_phase_samples`
- `m_tcc_logical_attempt_execution_cycles`
- `m_tcc_max_logical_attempt_execution_cycles`
- `m_tcc_logical_attempt_terminal_cycles`
- `m_tcc_max_logical_attempt_terminal_cycles`
- `m_tcc_logical_attempt_phase_accounting_checks`
- `m_tcc_logical_attempt_phase_accounting_violations`
- `m_tcc_logical_attempt_abort_before_commit`
- `m_tcc_logical_attempt_blocked_by_*`
- `m_tcc_max_logical_attempt_terminal_blocker_class`
- `m_tcc_max_logical_attempt_terminal_blocker_context_plus_one`
- `m_tcc_max_logical_attempt_terminal_blocker_transaction`

## Verification

Run:

```bash
util/tcc_experiments/run_tcc_attempt_phase_accounting.sh
```

The script reuses the six-case logical-response matrix and adds these oracles:

1. phase sample count equals the existing ordinary-attempt bound-check count;
2. every attempt passes exact tick accounting;
3. aggregate `execution_cycles + terminal_cycles == attempt_cycles`;
4. the forced conflict case records one conflict blocker and one pre-TCOMMIT
   abort while retaining the correct final commit;
5. recovery-only cases produce no `A` phase samples because they are covered
   by the separate `P/W/E/C` checker.

Observed results on `build/X86_TCC_OPT/gem5.opt`:

| Case | A samples | A_exec cycles | A_terminal cycles | A cycles | Result |
| --- | ---: | ---: | ---: | ---: | --- |
| ordinary_positive | 96 | 416805 | 50121 | 466926 | PASS |
| conflict_positive | 2 | 296 | 105 | 401 | PASS |
| attempt_negative | 64 | 228200 | 29386 | 257586 | PASS |
| gap_negative | 2 | 296 | 105 | 401 | PASS |
| immediate_positive | 0 | 0 | 0 | 0 | PASS (recovery excluded) |
| total_negative | 0 | 0 | 0 | 0 | PASS (recovery excluded) |

All six cases completed, all phase-accounting violations were zero, and the
original logical-response positive/negative-control expectations remained
unchanged.

## Interpretation and next actuator

The change proves that the modeled `A` interval is now observable as two
non-overlapping components. It does **not** yet prove a universal finite
execution bound: arbitrary user code between TSTART and TCOMMIT can run for an
unbounded number of instructions unless the programming model supplies a
transaction budget.

The next behavior-changing step should therefore be explicit and narrow:

1. add a configurable transaction-execution budget and deadline-abort policy
   for `A_exec`;
2. keep the existing commit/FIFO/network actuators for `A_terminal`;
3. run positive, boundary, and over-budget negative controls before enabling
   the execution deadline in application experiments.


# TCC ordinary terminal pre-token deadline report

Date: 2026-10-21

## Objective

The previous runtime actuator bounded ordinary transaction execution from
TSTART to the first TCOMMIT (`A_exec`).  This stage refines the remaining
ordinary terminal interval at the global commit-token grant:

```text
A_attempt = A_exec + A_terminal
A_terminal = A_pre-token + A_post-token
```

`A_pre-token` is the reversible interval from first TCOMMIT to token grant.
`A_post-token` is the protected commit interval from token grant to terminal
completion.  Only `A_pre-token` is given an aborting deadline because all
writes are still private before token grant.  Once commit-data collection has
started (`m_commit_data_sent`), abort remains forbidden.

## Implementation

- `configs/ruby/TCC.py` and `src/mem/ruby/system/Sequencer.py` expose:
  - `--tcc-enforce-logical-terminal-pretoken-deadline`;
  - `--tcc-bound-logical-terminal-pretoken-cycles=N`.
- `TCCSequencer::tmCommit()` arms a generation-tagged watchdog at the first
  ordinary TCOMMIT.
- `TCCSequencer::tryAcquireCommitToken()` synchronously checks the complete
  pre-token budget before FIFO/token acquisition and retires the watchdog at
  the exact token-grant tick.
- The asynchronous event fires at `bound + 1` cycles, calls the existing
  deadline-abort/checkpoint-restart path, and schedules conflict-style restart.
- Ordinary aborts before grant cancel the watchdog.  Retry-bound serialized
  recovery and capacity-overflow attempts that already own the token are
  explicit exclusions.
- `recordLogicalAttemptPhases()` records and checks both exact identities in
  gem5 ticks.  New aggregate counters expose pre-token/post-token cycles,
  maxima, split checks, and violations.

## Safety invariants

The implementation validates that a live pre-token watchdog implies:

- the transaction and commit-wait phase are active;
- the commit token is not owned;
- commit-data collection has not begun;
- the attempt is ordinary rather than serialized recovery;
- the watchdog start tick equals the first-TCOMMIT tick.

The watchdog is retired immediately after token grant and before any
`COMMIT_COLLECT` message.  `clearTransaction()` rejects live deadline state.
This preserves the existing rule that no transaction can abort after commit
data starts becoming externally visible.

## Focused tests

Command:

```sh
util/tcc_experiments/run_tcc_terminal_pretoken_deadline.sh
```

All three focused cases pass:

| Case | Purpose | Key result |
|---|---|---|
| `on_time` | normal token grants | 2 begins, 2 commits, 0 aborts; arms=2, met grants=2; terminal 110 cycles = pre-token 2 + post-token 108 |
| `watchdog_recovery` | forced negative control | 8-cycle test delay with budget 4; exactly 1 event deadline abort at 5 cycles; serialized recovery acquired the token and committed; final RMW result passed |
| `conflict_cancellation` | non-deadline cleanup | one pre-token commit-prepare conflict; arms=1, cancellations=1, deadline aborts=0; serialized recovery committed the correct rebuilt line |

All focused samples report zero terminal-split accounting violations.  The
negative control has pre-token=5, post-token=0 at abort, confirming that the
attempt was stopped before token grant rather than during publication.

## Adjacent regression

- ordinary-attempt phase accounting: **6/6 PASS**;
- execution deadline: **5/5 PASS**;
- retry-gap deadline: **3/3 PASS**;
- serialized-recovery timing: **3/3 PASS**.

The implementation also compiles successfully in all three maintained build
variants: `X86_TCC` (Basic), `X86_TCC_OPT` (FIFO/optimized), and
`X86_TCC_ADAPT` (Adaptive).

The expanded attempt matrix measured, for example, the 96-sample ordinary
positive case as:

```text
execution 416805 + terminal 50121 = total 466926 cycles
pre-token 8235 + post-token 41886 = terminal 50121 cycles
```

Both exact identities passed with zero violations.

## Scope and remaining limitation

This stage enforces the reversible part of `A_terminal`; it does not claim a
single aborting deadline for the irreversible protected commit stream.
`A_post-token` contains collect, install, publish, release, and acknowledgement
traffic.  Its predictability continues to rely on the existing token-hold
phase bounds and the documented closed-world Ruby/network assumptions.

The next minimal task is therefore to compose the already checked post-token
subphase bounds into an explicit `A_post-token` bound and then make the outer
ordinary-attempt bound use:

```text
A_attempt_bound = A_exec_bound + A_pre-token_bound + A_post-token_bound
```

That composition should fail configuration when any required post-token
component is absent, rather than treating a finite observed run as a universal
worst-case proof.

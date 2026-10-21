# TCC protected commit-service deadline report

Date: 2026-10-21

## Scope

This stage turns the post-token part of the composed ordinary-attempt bound
from a completion-only check into an optional live watchdog.  It does **not**
claim that the Ruby network or controller now guarantees a finite service
time under arbitrary traffic.

The already implemented composed accounting is:

```text
A_bound = E_bound + Q_bound + H_bound
H_bound = H_packet + H_collect + max(H_install, H_L1) + H_release + H_control
```

`E` and `Q` can still terminate an ordinary attempt by a restartable abort
while speculative writes remain private.  After token grant, commit data can
enter the externally visible path, so the new watchdog **fails the simulation**
on a deadline miss.  It never rolls back a partially published commit.

## Implementation

- New opt-in `--tcc-fail-stop-protected-service-deadlines` is declared in
  `configs/ruby/TCC.py`, forwarded through `src/mem/ruby/system/Sequencer.py`,
  and requires `--tcc-compose-logical-attempt-bound`.
- `TCCSequencer::tryAcquireCommitToken()` arms a transaction-serial-specific
  `H_bound` watchdog for an ordinary commit.  A stale scheduled event is
  ignored after completion or cancellation by checking its generation.
- `TCCSequencer::tmCommit()` arms packet, collect, publish, and release
  watchdogs when each phase starts; the corresponding readiness or final ACK
  callback retires them.  `publish` includes directory install and remote L1
  publication, which run in parallel.
- Each live watchdog checks token ownership, the same transaction serial,
  elapsed cycles, and pending collect/install/publish/release ACK counts.
- `TCCSequencer::finishTokenHold()` checks the complete protected interval
  before retiring the token watchdog.  State invariants reject leaked deadline
  state after transaction completion.
- Serialized capacity-overflow and final retry-recovery transactions remain
  excluded from this **ordinary** attempt bound; they have separate timing
  accounting and must not be silently classified as ordinary commits.

## Reproduction

Run on the gem5 v25 TCC branch:

```sh
util/tcc_experiments/run_tcc_protected_service_deadlines.sh
```

The script uses `build/X86_TCC_OPT/gem5.opt`, `TimingSimpleCPU`, Ruby TCC,
strict commit boundaries, event-driven commit, the composed attempt-bound
configuration, and `tests/tm` binaries.  Its result directory is
`results/tcc_protected_service_deadlines/`; every case has a `console.log`,
and completed cases have `stats.txt` and `config.ini`.

| Case | Purpose | Observed result |
|---|---|---|
| `positive` | Normal empty and nonempty commits | 2 commits, 0 aborts; 2/2 token watchdogs and 5/5 phase watchdogs completed. |
| `two_core_conflict` | Token ownership and recovery exclusion | 2 commits, 1 abort; one ordinary token hold monitored and completed; the recovery commit was not mislabeled ordinary. |
| `service_negative` | Live deadline, deliberately impossible collect bound | Simulation exits nonzero at core 0, transaction 1: `phase=collect elapsed=2 bound=1 data_acks=1`; no post-publication rollback is attempted. |
| `configuration_negative` | Reject flag without composition | Configuration exits nonzero with the expected prerequisite error. |

Matrix result: **4/4 PASS**.  The adjacent existing scripts
`run_tcc_composed_attempt_bound.sh` and
`run_tcc_terminal_pretoken_deadline.sh` also remain **3/3 PASS** each.
The changed source builds successfully in `X86_TCC_OPT`, `X86_TCC`, and
`X86_TCC_ADAPT`; Basic and Adaptive build logs are retained under the same
result directory.

The positive run exposes counters including
`m_tcc_protected_token_deadline_arms`,
`m_tcc_protected_token_deadline_completions`,
`m_tcc_protected_service_phase_deadline_arms`, and
`m_tcc_protected_service_phase_deadline_completions`.
Scheduled events from retired phases are counted separately as stale events;
they are not misses.

## Interpretation and next step

The tests demonstrate that the selected configured bounds are enforced as
runtime contracts in these small scenarios, that the miss detector is live,
and that the owner/ACK diagnostics identify the blocked phase.  They do not
prove a universal worst-case response time for arbitrary network load.

The next minimum step is to close the remaining source of conditionality:
document the closed-world traffic assumptions, then either reserve network
and controller service for the token owner or reject configurations whose
topology/arbitration cannot meet the declared phase budgets.  That is a
separate scheduling guarantee, not an additional timeout counter.

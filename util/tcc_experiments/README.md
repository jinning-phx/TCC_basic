# SPLASH-3 experiments for the independent TCC protocol

These scripts run transactional SPLASH-3 LU and FFT on gem5 v25 in SE mode.
They require an external SPLASH-3 source tree; benchmark sources and result
directories are intentionally not placed in the gem5 repository.

## Transaction boundaries

- LU: one transaction per `lu0`, `bdiv`, `bmodd`, or `bmod` data-block
  operation.
- FFT: one transaction per column FFT/copy and per transpose sub-row.
- pthread creation and barriers remain outside transactions.
- The chosen boundaries keep the observed write set below the default 8 KiB
  TCC private write buffer.

The `splash3_overlay` directory contains the exact source overlays used for
the experiments. Prepare a copied SPLASH-3 tree with:

```sh
SPLASH3_ROOT=/path/to/Splash-3-TCC ./prepare_splash3_tcc.sh
```

Run the default 2/4/8/16-core matrices with:

```sh
./run_splash3_lu_tcc.sh
./run_splash3_fft_tcc.sh
```

Each result point contains `command.txt`, `console.log`, `host_time.txt`,
`stats.txt`, `config.ini`, and `config.json`. Generate a CSV with:

```sh
python3 summarize_splash3_tcc.py /path/to/result-root > summary.csv
```

The checked experiment inputs are LU `-n128 -b16 -t` and FFT `-m12 -t`.
They are reduced simulation inputs, not claims for the full recommended
SPLASH-3 input sizes.

## Commit-arbiter scaling diagnostic

Build and run the independent pthread commit-contention test with:

```sh
MODES="basic fifo adaptive" CORES="2 4 8 16" \
    RUN_TIMEOUT=30s ./run_tcc_arbiter_scaling.sh
```

The script builds `tests/tm/tcc_arbiter_pthread_v25.c` as a static binary and
writes a tab-separated summary.  See `ARBITER_SCALING_RESULTS.md` for the
SPLASH-3 scaling results, timeout snapshots, and the current liveness finding.

## Commit-wait tail latency

`TCCSequencer` records a fixed-bin commit-wait distribution independently for
every core.  Extract the per-core rows and the correctly merged `all` row with:

```sh
python3 extract_tcc_commit_tail.py /path/to/stats.txt
```

The P95, P99, and P99.9 columns are nearest-rank estimates.  Each value is the
inclusive upper bound of the 16-cycle bucket containing that rank; the maximum
column remains the exact observed maximum.  The fixed range is 0--65,536
cycles.  If a percentile falls in the overflow bucket, the exact maximum is
reported as a conservative upper bound.  `samples_match` must be `PASS`, which
checks that distribution samples equal transactions entering commit wait.

These finite-trace percentiles and maxima characterize observed tail latency;
they are not a proof of a static worst-case bound.

## Strict-FIFO end-to-end WCL check

`run_tcc_fifo_e2e_bound.sh` checks three separately configured timing
assumptions and the resulting admission-to-terminal bound:

```text
WCL_fifo_e2e <= (N - 1) * (H + G) + A + H
```

- `H`: maximum token-hold service time;
- `G`: maximum release-to-next-grant gap while the FIFO remains backlogged;
- `A`: maximum idle-head FIFO admission-to-grant time, including registered
  request sampling and commit-snapshot preparation.

Run the default 4/8/16-core no-conflict matrix with:

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_fifo_e2e_bound.sh
```

The checker applies to strict FIFO with at most one outstanding request per
core, event-driven wakeup, and no overflow, ordered transaction, verification
gate, or pre-FIFO deferral on checked transactions.  The summary reports such
cases as exclusions instead of silently treating them as bounded samples.

The intentional negative control delays an already-admitted idle head and
requires the `A` checker to report a violation while the application result
remains correct:

```sh
RESULT_ROOT=/path/to/negative-results \
    ./run_tcc_fifo_e2e_negative_control.sh
```

## Bounded commit-data preparation retries

`run_tcc_bounded_commit_prepare.sh` verifies the optional finite retry policy
for the pre-token commit-snapshot preparation path.  A retry budget of one
allows the deliberately invalidated partial-line snapshot to be rebuilt and
committed.  A budget of zero requires the same first failure to abort before
any commit data is published; architectural restart must then complete with
the same correct final memory contents.

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_bounded_commit_prepare.sh
```

The policy is enabled by `--tcc-bounded-commit-prepare`; the value passed to
`--tcc-commit-prepare-retry-budget` is the number of failed preparation
attempts tolerated by one transaction attempt.  It is disabled by default.
Strict-FIFO end-to-end WCL checking requires the policy to be enabled so that
snapshot reconstruction cannot retry indefinitely outside the stated timing
assumptions.

## Logical-transaction retry-abort bound checker

`run_tcc_retry_abort_bound.sh` verifies that conflict aborts and runtime
deadline aborts are counted across automatic restarts as one logical
transaction episode.  It runs a deadline positive control (`R=1`), the same
workload as a negative control (`R=0`), and a deterministic repeated-read
conflict positive control:

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_retry_abort_bound.sh
```

Enable the checker with `--tcc-retry-abort-bound-check` and configure the
allowed number of restartable aborts with
`--tcc-bound-retry-aborts=<R>`.  The checker reports a violation without
changing architectural execution, so the negative control must both finish
with correct output and record exactly one violation.  This proves that the
oracle is live independently of the enforcement mechanism.

## Enforced retry-abort bound

`run_tcc_retry_abort_bound_enforcement.sh` verifies the optional progress
policy that acts on the logical retry counter.  After `R` restartable aborts,
the next attempt must acquire the strict-FIFO global commit token before its
first transactional data access and retain it through commit:

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_retry_abort_bound_enforcement.sh
```

The matrix covers a conflict-triggered recovery (`R=1`), a FIFO-deadline
recovery (`R=1`), and immediate serialization (`R=0`).  Enable the policy with
`--tcc-enforce-retry-abort-bound`; it also requires
`--tcc-retry-abort-bound-check` and strict FIFO arbitration.  Recovery-token
waiting has a separate state from capacity-overflow serialization and is
woken by Ruby token-state notifications through the normal CPU request retry
path.

The guarantee excludes nontransactional/DMA writers, explicit aborts, and
other agents that can modify a recovery transaction's read set without using
the TCC commit token.  It bounds modeled conflict/deadline retry aborts under
the documented assumptions; it is not by itself a wall-clock WCRT proof.

## Retry-recovery phase timing

`run_tcc_retry_recovery_timing.sh` measures and checks the attempt that is
serialized after the logical retry-abort limit is reached.  The complete
TSTART-to-terminal latency is decomposed into four non-overlapping phases:

```text
L_recovery = P_pre-token + W_token + E_protected + C_commit
```

- `P_pre-token`: TSTART to the first transactional data access that requests
  the early token;
- `W_token`: first early-token request to grant;
- `E_protected`: grant to the first TCOMMIT request while the token is held;
- `C_commit`: first TCOMMIT request to terminal commit completion.

Run the positive, negative-control, and immediate-serialization cases with:

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_retry_recovery_timing.sh
```

The checker first verifies the exact identity in gem5 ticks for every complete
sample.  It then compares each phase with the four independently configured
cycle bounds and compares the total with their checked sum.  The intentional
negative control sets only the protected-execution bound to zero; execution
must still finish correctly while exactly that checker fires.  This separates
checker liveness from program correctness.

Enable the checker with `--tcc-retry-recovery-timing-check` and configure the
four bounds with `--tcc-bound-recovery-pretoken-cycles`,
`--tcc-bound-recovery-token-wait-cycles`,
`--tcc-bound-recovery-execution-cycles`, and
`--tcc-bound-recovery-commit-cycles`.  The feature is observational: exceeding
a bound records a violation but does not terminate or reschedule the
transaction.  A finite WCRT claim therefore still requires justified finite
bounds for all four phases and the documented closed-world token assumptions.

## Complete logical-transaction response bound

`run_tcc_logical_response_bound.sh` extends the serialized-recovery checker
across the complete logical transaction, including failed attempts and the
time between an abort and the next TSTART.  With at most `R` restartable
aborts, the composed bound is:

```text
F = P_pre-token + W_token + E_protected + C_commit
L_logical <= R * (A_attempt + G_restart) + F
```

`A_attempt` bounds one ordinary TSTART-to-terminal attempt and `G_restart`
bounds one restartable-abort-to-next-TSTART gap.  A transaction committing
before it reaches `R` aborts is also covered conservatively; a transaction
that reaches `R` uses the enforced serialized recovery measured by `F`.

Run the ordinary-success, conflict/recovery, immediate-recovery, and three
negative-control cases with:

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_logical_response_bound.sh
```

Enable the outer checker with `--tcc-logical-response-bound-check`, set
`A_attempt` using `--tcc-bound-logical-attempt-cycles`, and set `G_restart`
using `--tcc-bound-logical-retry-gap-cycles`.  It requires retry-recovery
timing checking, which in turn requires retry-bound enforcement and the strict
FIFO arbiter.  Every committed sample is checked in ticks for the exact
identity `attempts + restart gaps + final recovery = first TSTART to final
commit`.  Explicit abort/restart episodes, recovery aborts, and episodes that
exceed `R` are reported separately rather than admitted to the bound.

The checker is an oracle, not a deadline actuator.  Passing a finite run only
shows that the configured conditional bounds held on that run; static or
enforced finite values for `A_attempt`, `G_restart`, and all four recovery
phases are still required for a universal WCRT claim.

## Runtime retry-gap deadline

`run_tcc_retry_gap_deadline.sh` exercises the first runtime actuator for the
outer logical-response model.  Enable it with
`--tcc-enforce-logical-retry-gap-deadline`.  On every restartable abort it:

1. clamps the requested conflict/deadline backoff to
   `--tcc-bound-logical-retry-gap-cycles` (or to zero if the watchdog has
   already reported a late restart);
2. arms an independent event for `G_restart + 1` cycles after the abort;
3. retires the deadline when the next TSTART begins;
4. records whether the complete abort-to-TSTART interval met or missed the
   deadline, independently of the post-hoc logical-response checker.

Run the focused matrix with:

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_retry_gap_deadline.sh
```

The matrix includes an on-time one-cycle restart, a requested 64-cycle
backoff clamped to `G_restart=4`, and a verification-only three-cycle delay
inserted after that clamp.  The last case must complete correctly while the
watchdog fires at cycle five and the later TSTART records a seven-cycle gap.
The test-only delay is selected with
`--tcc-test-retry-gap-extra-delay-cycles`; production runs must leave it zero.

This mechanism enforces the programmable backoff part of `G_restart` and
monitors the complete interval.  It cannot preempt an unavailable CPU thread
or make a delayed CPU event run retroactively.  Therefore zero watchdog misses
is required evidence for the CPU/restart-control timing assumption; a hard RTL
guarantee still requires a bounded checkpoint-restore/restart controller.

## Ordinary-attempt phase accounting

`run_tcc_attempt_phase_accounting.sh` decomposes the ordinary-attempt term in
the logical response bound as `A = A_exec + A_terminal`. It reuses the six
logical-response cases, checks exact phase accounting, attributes the forced
conflict abort to its live blocker, and confirms that serialized recovery
remains exclusively covered by the existing `P/W/E/C` decomposition.

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_attempt_phase_accounting.sh
```

The new `m_tcc_logical_attempt_blocked_by_*` statistics classify the state
observed at an abort (conflict, outstanding Ruby request, timestamp order,
commit deferral, retry priority, FIFO/token arbitration, data preparation, or
packet/network wait). `TCC_ATTEMPT_PHASE` traces carry the two phase lengths
and, where available, the blocking core and transaction serial. This stage is
observational and does not impose an execution deadline.

## Ordinary execution-phase deadline

`run_tcc_execution_deadline.sh` turns the ordinary `A_exec` term into a
runtime control. Enable it with
`--tcc-enforce-logical-execution-deadline` and set the budget with
`--tcc-bound-logical-execution-cycles`. Each ordinary TSTART arms a
generation-tagged watchdog for `A_exec + 1` cycles. The first TCOMMIT retires
an on-time watchdog; a late terminal request or watchdog event produces one
restartable deadline abort. Once the configured retry limit is reached, the
serialized recovery attempt is deliberately excluded and remains covered by
the existing `P_pre-token/W_token/E_protected/C_commit` bounds.

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_execution_deadline.sh
```

The five cases check on-time retirement, a watchdog abort followed by a
correct serialized recovery commit, token acquisition by an empty recovery,
cancellation by a real RAW-conflict abort, and cancellation by a
program-requested explicit abort. The last case also checks that a plain
TMABORT is never converted into an automatic retry.

This actuator bounds `A_exec`, not the complete ordinary attempt. A complete
bound still requires a separately justified or enforced `A_terminal`, plus
the retry-gap and recovery-phase assumptions in the composed formula:

```text
L_logical <= R * (A_exec + A_terminal + G_restart)
             + (P_pre-token + W_token + E_protected + C_commit)
```

## Reversible pre-token terminal deadline

`run_tcc_terminal_pretoken_deadline.sh` refines the ordinary terminal term at
the exact commit-token grant boundary:

```text
A_terminal = A_pre-token + A_post-token
```

`A_pre-token` starts at the first TCOMMIT and ends when the global commit token
is granted.  All transactional writes are still private in this interval, so
`--tcc-enforce-logical-terminal-pretoken-deadline` can safely abort and retry
an attempt that exceeds
`--tcc-bound-logical-terminal-pretoken-cycles`.  The generation-tagged
watchdog is retired before commit-data collection begins.  Serialized recovery
and capacity-overflow attempts that already hold the token at TCOMMIT are
reported as explicit exclusions rather than being misclassified.

`A_post-token` runs from token grant through collect, publish, release, and
terminal completion.  It is measured separately, but this actuator never
aborts it: after commit-data collection begins, part of the transaction may
already be externally visible.  Its finite bound remains the responsibility
of the existing token-hold phase checks.

```sh
RESULT_ROOT=/path/to/results \
    ./run_tcc_terminal_pretoken_deadline.sh
```

The focused positive case checks two on-time grants.  The negative control
injects an eight-cycle verification-only delay before token acquisition under
a four-cycle budget; the event must abort the ordinary attempt, serialized
recovery must commit the correct result, and no post-token abort is allowed.
The third case forces a real pre-token commit-prepare conflict and requires
that it cancel, rather than trigger, the deadline before serialized recovery.
Both this script and `run_tcc_attempt_phase_accounting.sh` verify the exact
identities `A_exec + A_terminal = A_attempt` and
`A_pre-token + A_post-token = A_terminal`.

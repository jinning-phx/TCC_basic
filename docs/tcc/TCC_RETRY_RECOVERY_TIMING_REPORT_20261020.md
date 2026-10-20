# TCC retry-recovery phase timing report

Date: 2026-10-20

## 1. Objective

The enforced logical retry-abort bound guarantees that, after `R` modeled
restartable aborts, the next attempt obtains the strict-FIFO commit token before
its first transactional data access and retains it through commit.  That policy
removes further modeled TCC conflict/deadline aborts, but a retry-count bound is
not yet a wall-clock response-time bound.

This change exposes and machine-checks every interval in that serialized
recovery attempt:

```text
L_recovery = P_pre-token + W_token + E_protected + C_commit
```

Omitting `P_pre-token` would leave the interval between TSTART and the first
transactional data access outside the claimed bound.

## 2. Timing boundaries

| Phase | Start event | End event | Meaning |
|---|---|---|---|
| `P_pre-token` | TSTART | first recovery data access requests token | code and non-memory work before early-token admission |
| `W_token` | first early-token request | token grant | strict-FIFO arbitration and preceding token holders |
| `E_protected` | token grant | first TCOMMIT | transaction body executed while globally serialized |
| `C_commit` | first TCOMMIT | terminal commit completion | write-set preparation/publication and completion |

The implementation records all boundaries as gem5 `Tick` values.  For each
complete committed recovery sample it first checks the exact tick identity

```text
(request - begin) + (grant - request) +
(tcommit - grant) + (terminal - tcommit) == (terminal - begin).
```

Only after this exact check are intervals converted to cycles for statistics
and configured-bound comparison.

## 3. Implementation

### Configuration

`configs/ruby/TCC.py` and `src/mem/ruby/system/Sequencer.py` add:

- `--tcc-retry-recovery-timing-check`;
- `--tcc-bound-recovery-pretoken-cycles`;
- `--tcc-bound-recovery-token-wait-cycles`;
- `--tcc-bound-recovery-execution-cycles`;
- `--tcc-bound-recovery-commit-cycles`.

The timing checker requires retry-bound enforcement.  Supplying a nonzero
phase bound while the checker is disabled is rejected, avoiding a configured
but inactive contract.  Zero is allowed deliberately for negative controls.

### Event markers and checker

`src/mem/ruby/system/TCCSequencer.cc` records:

1. the first early-token request at the first transactional data access of a
   recovery attempt;
2. successful early-token acquisition;
3. the first TCOMMIT request;
4. terminal completion in `clearTransaction()`.

`finishRetryBoundRecoveryTiming()` checks event ordering, exact phase
accounting, per-phase bounds, and the overflow-checked sum of configured
bounds.  Aborted or marker-incomplete attempts are counted as explicit
exclusions rather than silently entering the bounded sample set.

The new statistics include phase totals and maxima, sample/exclusion counts,
exact-accounting checks, per-phase checks and violations, and total-bound
checks and violations.

## 4. Reproduction

Build used:

```sh
scons build/X86_TCC_OPT/gem5.opt -j4
```

Test command:

```sh
RESULT_ROOT=results/tcc_retry_recovery_timing_final \
  bash util/tcc_experiments/run_tcc_retry_recovery_timing.sh
```

All runs use Ruby, `TimingSimpleCPU`, the strict commit boundary,
event-driven token wakeup, strict FIFO arbitration, retry-abort checking, and
retry-bound enforcement.  The result directories contain `stats.txt` and
`config.ini` for every case.

## 5. Results

| Case | Cores | Commits / aborts | Timing samples | Main result |
|---|---:|---:|---:|---|
| `conflict_positive` | 2 | 2 / 1 | 1 | exact accounting passes; 0 phase and total violations |
| `conflict_execution_negative` | 2 | 2 / 1 | 1 | program passes; exactly 1 protected-execution violation |
| `immediate_r0` | 3 | 96 / 0 | 96 | 96 accounting checks, 384 phase checks, 0 violations |

The conflict-recovery sample measured:

```text
P=6, W=54, E=4221, C=113 cycles
6 + 54 + 4221 + 113 = 4394 cycles total.
```

For the 96 immediate-serialization samples, the largest value observed for
each statistic across the three cores was:

| Statistic | Observed maximum (cycles) |
|---|---:|
| `P_pre-token` | 243 |
| `W_token` | 10,704 |
| `E_protected` | 5,254 |
| `C_commit` | 435 |
| `L_recovery` | 16,210 |

The phase maxima can come from different transactions and therefore must not
be summed and presented as one observed transaction.  The bound checker uses
the sum of independently configured safe phase bounds, whereas the reported
`L_recovery` maximum is the largest actually observed per-transaction total.

## 6. What is proved and what is not

The tests establish that:

- all four recovery intervals are covered without gaps or overlap in the exact
  tick accounting;
- configured phase and total oracles are live;
- the checker does not change architectural correctness;
- conflict-triggered and immediate (`R=0`) recovery paths both generate valid
  samples;
- the observed runs respect the deliberately generous positive bounds.

They do not prove universal finite values for `P`, `W`, `E`, or `C`.  In
particular, finite wall-clock WCRT still depends on a bounded transaction body,
bounded cache/memory service, bounded commit preparation/publication, strict
FIFO assumptions, and exclusion or explicit control of non-TCC agents.  The
current feature detects bound violations; it does not enforce a phase deadline
or define a terminal failure policy when a deadline is exceeded.

## 7. Next step

Derive safe configuration bounds from the existing FIFO admission/handoff,
token-hold, commit-preparation, and execution controls, then add one integrated
logical-transaction response-time checker covering initial attempts, at most
`R` restartable aborts, and the final four-phase serialized recovery.  Keep an
intentional negative control for every composed term before making a WCRT
claim.

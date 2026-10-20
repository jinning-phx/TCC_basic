# TCC logical-transaction response-bound report

Date: 2026-10-20

## 1. Objective

The previous stages established that a logical transaction enters serialized
recovery after at most `R` restartable conflict/deadline aborts, and that the
final recovery is exactly decomposed into four timing phases.  Those properties
do not cover time already spent in failed attempts or between abort and
restart.  This stage adds a checker whose sample starts at the first TSTART and
ends at the final successful commit.

## 2. Bound model

Define:

- `R`: maximum number of restartable aborts;
- `A`: TSTART-to-terminal bound for one ordinary attempt;
- `G`: restartable-abort-to-next-TSTART bound;
- `P`: final recovery TSTART to first early-token request;
- `W`: early-token request to grant;
- `E`: grant to first TCOMMIT;
- `C`: first TCOMMIT to terminal completion;
- `F = P + W + E + C`.

The conditional response bound is:

```text
L_logical <= R * (A + G) + F.
```

At `R` aborts there are `R` failed attempts, `R` restart gaps, and one
serialized recovery.  An earlier success after `k < R` aborts costs at most
`(k + 1)A + kG`, which is also covered conservatively.  All static-bound
additions and multiplications are overflow checked during initialization.

## 3. Implementation

`configs/ruby/TCC.py` and `src/mem/ruby/system/Sequencer.py` add:

- `--tcc-logical-response-bound-check`;
- `--tcc-bound-logical-attempt-cycles`;
- `--tcc-bound-logical-retry-gap-cycles`.

`src/mem/ruby/system/TCCSequencer.cc` keeps logical timing state outside the
state cleared for one physical attempt:

1. first TSTART records the logical start;
2. a restartable abort accumulates the failed attempt and opens a retry gap;
3. the next TSTART closes and checks that gap;
4. an ordinary commit adds its final attempt, while a recovery commit uses the
   four-stage recovery interval;
5. final commit checks exact accounting and the composed bound, then resets the
   episode.

Explicit abort/restart requests censor the episode.  A recovery abort or an
episode exceeding `R` is explicitly excluded rather than admitted as bounded.

For every committed episode, the implementation first checks in gem5 ticks:

```text
sum(attempts) + sum(restart gaps) + final recovery
    == final commit tick - first TSTART tick.
```

For an early ordinary commit, the recovery term is zero and the final attempt
is included in `sum(attempts)`.

## 4. Reproduction

```sh
scons build/X86_TCC_OPT/gem5.opt -j4

RESULT_ROOT=results/tcc_logical_response_bound_final \
  bash util/tcc_experiments/run_tcc_logical_response_bound.sh
```

Runs use Ruby, `TimingSimpleCPU`, strict transaction boundaries, event-driven
wakeup, strict FIFO recovery, and static test binaries.  Every result directory
contains `stats.txt`, `config.ini`, `config.json`, and `console.log`.

## 5. Results

| Case | Purpose | Result |
|---|---|---|
| `ordinary_positive` | commit before `R=1` | 96 ordinary samples, 0 accounting/bound violations |
| `conflict_positive` | one RAW abort then recovery | 2 commits, 1 abort, 1 ordinary + 1 recovery sample, 0 violations |
| `attempt_negative` | `A=0` | program PASS, exactly 64 attempt violations |
| `gap_negative` | `G=0` | program PASS, exactly 1 gap violation |
| `immediate_positive` | `R=0` | 96 recovery samples, 0 accounting/bound violations |
| `total_negative` | every term is zero | program PASS, exactly 64 total violations |

The conflict case gives a nested accounting example:

```text
winning logical transaction = 118 cycles

retried logical transaction:
  failed ordinary attempt = 283 cycles
  abort-to-restart gap     =   1 cycle
  final recovery           = 4394 cycles
  logical total            = 4678 cycles

283 + 1 + 4394 = 4678.
```

The final recovery independently satisfies:

```text
6 + 54 + 4221 + 113 = 4394 cycles.
```

The largest observed ordinary response in the three-core run was 6,458
cycles.  The largest immediate-serialization response was 16,210 cycles and
exactly matched that transaction's recovery total.

## 6. Established properties

The tests establish that:

- timing state survives automatic architectural restart without leaking into
  unrelated logical transactions;
- attempts, restart gaps, and recovery form a gap-free, non-overlapping
  decomposition;
- early success and bound-triggered recovery share one conservative formula;
- attempt, gap, and total oracles are live independently of program
  correctness;
- a timing violation records evidence without changing the program result.

## 7. Remaining limitation

This is a conditional, observational WCRT checker, not a universal WCRT proof.
The finite run does not derive safe finite values for `A`, `G`, `P`, `W`, `E`,
or `C` for every program and memory-system state.  The checker warns but does
not yet impose attempt/gap deadlines or a terminal failure policy.  External
non-TCC writers remain outside the documented closed-world token assumptions.

## 8. Next step

Replace generous experimental values with justified bounds or enforced
deadlines.  The smallest increment is to bound and enforce `G`, because it is a
narrow CPU/restart-control interval.  Then decompose `A` into execution,
rollback, and terminal-control terms with explicit contracts suitable for a
SystemC/RTL model.

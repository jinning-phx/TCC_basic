# TCC Online Invariant Checks — 2026-09-19

Repository commit under test: parent `c446aab` plus the invariant-check change.

## Checks added

- local Sequencer token state must equal the RubySystem global commit owner;
- an inactive transaction must retain no commit wait/token, doom, overflow,
  read-set, write-buffer, or write-line state;
- a transaction receiving a terminal event must be active;
- each dynamic transaction serial may receive only one terminal event;
- commit-token ownership outside commit wait is legal only for serialized
  overflow handling;
- transaction serial wraparound is rejected.

The existing commit-time version validation remains the enforcement point that
prevents a stale reader from reaching publication.

## Build

```sh
env PATH=/usr/bin:/bin /usr/bin/scons build/X86_TCC/gem5.opt -j4
```

Result: PASS.

## Directed regression

```sh
RESULT_ROOT=/home/bxcui/gem5/benchmarks/results/tcc_invariants_20260919 \
REPETITIONS=1 RUN_TIMEOUT=120s \
util/tcc_experiments/run_tcc_minimal_semantics.sh
```

| Test | Exit | PASS marker | Commits | Aborts |
|---|---:|---:|---:|---:|
| WAW/WAR ordered | 0 | 1 | 2 | 0 |
| multiwrite restore | 0 | 1 | 2 | 1 |
| buffered multiwrite | 0 | 1 | 1 | 0 |
| atomic snapshot | 0 | 1 | 192 | 64 |
| cross dirty line | 0 | 1 | 1 | 0 |
| capacity write 127 | 0 | 1 | 4 | 0 |
| capacity write 128 | 0 | 1 | 4 | 0 |
| capacity write 129 | 0 | 1 | 4 | 0 |

Additional current-binary runs:

- `tcc_timestamp_order_v25 --tcc-timestamp-commit-arbiter`: exit 0, PASS;
- `tcc_commit_ready_conflict_v25`: exit 0, PASS.

No invariant failure occurred. This shows compatibility with the covered paths;
it does not yet constitute deliberate negative/fault-injection validation of
each assertion.

## FIFO cross-protocol check

```sh
build/X86_TCC_OPT/gem5.opt ... \
  --num-cpus=2 --cmd=tests/tm/tcc_arbiter_pthread_v25 --options=2
```

Result: PASS; 64 commits, zero aborts, per-core maximum commit waits of 70 and
40 cycles. An initial invocation omitted `--options=2`; gem5 returned zero
while the simulated program printed exit code 2. It is excluded from PASS
evidence and demonstrates why both the application oracle and simulator log
must be checked.

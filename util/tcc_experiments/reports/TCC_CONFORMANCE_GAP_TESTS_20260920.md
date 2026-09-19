# TCC Conformance Gap Tests — 2026-09-20

## Dirty-read visibility

Test: `tests/tm/tcc_visibility.c`

A writer buffers two new values and delays commit. A remote observer first
checks that both old committed values remain visible, then checks that both new
values are visible after commit.

Three independent runs completed with:

- exit status 0;
- PASS marker;
- one committed writer transaction;
- no abort.

This is direct evidence for private speculative writes in the covered normal
capacity path.

## PC and architectural-register restoration

Test: `tests/tm/tcc_checkpoint_restore.c`

The child pins values to x86 registers r12, r13, and r14. At transaction begin,
r12 is zero. The transaction increments it, reads a value, and is forced to
conflict with a parent commit. Correct rollback restores the checkpoint and PC
to the first instruction after begin. The successful retry must therefore see:

- r12 attempt count equal to one, not two;
- r13 reloaded with the new committed value five;
- r14 recomputed from that value;
- final transactional output equal to 105.

Three independent runs each completed with exit 0, PASS, two commits, and
exactly one abort.

## Integrated minimum suite

Command:

```sh
RESULT_ROOT=/home/bxcui/gem5/benchmarks/results/tcc_minimal_conformance_20260920 \
REPETITIONS=1 RUN_TIMEOUT=120s \
util/tcc_experiments/run_tcc_minimal_semantics.sh
```

Result: 10/10 PASS. The suite now includes visibility and dedicated checkpoint
restoration alongside WAW/WAR, repeated writes, buffered stores, atomic
snapshots, dirty cross-line behavior, and 127/128/129 capacity boundaries.

## Claim boundary

These tests cover TimingSimpleCPU in syscall-emulation mode. They do not yet
establish equivalent checkpoint behavior for O3CPU, interrupts, exceptions,
I/O, or system calls executed inside a transaction.

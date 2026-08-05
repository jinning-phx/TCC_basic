# TCC migration to gem5 25

This branch rebases the independent TCC model on official gem5 v25.1.0.1
(upstream commit `c8222cc67a399bfc01e8658dd14b30d5bfd634f9`).  It does not modify or
depend on the legacy Python 2 gem5 checkout.

## Build configurations

```sh
scons build/X86_TCC/gem5.opt -j8
scons build/X86_TCC_OPT/gem5.opt -j8
scons build/X86_TCC_ADAPT/gem5.opt -j8
```

- `X86_TCC`: basic commit arbitration.
- `X86_TCC_OPT`: FIFO/fair commit arbitration.
- `X86_TCC_ADAPT`: adaptive commit arbitration.

All three use the independent `TCC` SLICC family, ownerless clean cache
states, private transactional write buffering in `TCCSequencer`, commit-packet
publication, read-set validation, and architectural restart on conflict.

## Build the minimal tests

```sh
make -C util/m5 build/x86/out/libm5.a
make -C tests/tm
```

Transaction-boundary operations use the inline x86 magic-instruction wrappers
in `include/gem5/m5ops.h`.  Do not replace begin/commit/abort with ordinary
out-of-line calls: a call pushes a return address while the transaction is
active, and an abort would discard that speculative stack write before `ret`.

## Reproduced checks

Basic buffering and explicit abort:

```sh
build/X86_TCC/gem5.opt -d m5out/v25-tcc-smoke \
  configs/deprecated/example/se.py --ruby --num-cpus=1 \
  --cpu-type=TimingSimpleCPU --cmd=tests/tm/tm_smoke_v25
```

Two-core visibility before and after commit:

```sh
build/X86_TCC/gem5.opt -d m5out/v25-tcc-visibility \
  configs/deprecated/example/se.py --ruby --num-cpus=2 \
  --cpu-type=TimingSimpleCPU --cmd=tests/tm/tcc_visibility_v25
```

Two-core RAW conflict, rollback, and retry:

```sh
build/X86_TCC/gem5.opt -d m5out/v25-tcc-raw-conflict \
  configs/deprecated/example/se.py --ruby --num-cpus=2 \
  --cpu-type=TimingSimpleCPU --cmd=tests/tm/tcc_clone_conflict_v25
```

The reproduced runs passed on 2026-08-05.  The RAW test records one conflict
abort and one remote read-set conflict on the restarted core.  The visibility
test observes old values before commit and new values only after commit.

## Current scope and limitations

This is a functional/event-level SE-mode model that participates in the Ruby
access path; it is not a cycle-exact RTL model.  Commit arbitration and packet
serialization add modeled delay, and commit packets traverse Ruby message
buffers.  The current checkpoint restores PC and non-misc architectural
register classes.  Misc/control registers, full-system interrupts, exceptions,
system calls and I/O inside transactions, nested transactions, and a bounded
hardware implementation of write-through undo overflow are not yet supported.

Generated `build/`, `m5out/`, and extensionless test executables are deliberately
excluded from source commits.

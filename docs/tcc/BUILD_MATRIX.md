# TCC Build and Validation Matrix

| Target | ISA | TCC protocol | Status |
|---|---|---|---|
| `build/X86_TCC_OPT/gem5.opt` | x86-64 | `TCC_OPT` | Rebuilt after ISA split; targeted semantic regression passed |
| `build/RISCV_TCC_OPT/gem5.opt` | RV64GC | `TCC_OPT` | New adaptation target |
| `build/RISCV_TCC/gem5.opt` | RV64GC | `TCC` | Build option provided |
| `build/RISCV_TCC_ADAPT/gem5.opt` | RV64GC | `TCC_ADAPT` | Build option provided |

Use the system Python configuration to avoid mixing the host Python installation
with Conda libraries:

```sh
nice -n 10 ionice -c 2 -n 7 \
    env PYTHON_CONFIG=/usr/bin/python3-config \
    scons build/RISCV_TCC_OPT/gem5.opt -j2
```

Do not set `LD_LIBRARY_PATH` to the Conda runtime when building gem5.

## RISC-V smoke tests

The tests use a static RV64 Linux-user ELF and the instruction-form m5ops ABI:

```sh
tests/tcc_semantics/riscv/run_riscv_smoke.sh
```

The suite checks:

1. begin/commit/abort and checkpoint restoration
2. read-your-writes and private transactional stores
3. LR/SC and AMO compatibility operations outside a transaction
4. two-core concurrent AMO serialization
5. two-core conflicting transactions and lost-update prevention

The runner executes one simulator at a time at low CPU and I/O priority.

## x86 regression after the ISA split

The rebuilt x86 target passed:

- `sem_rmw`: transactional read-modify-write
- `sem_commit_wait`: two-core commit completion
- `sem_locked_rmw`: x86 locked RMW with speculative overlay and rollback
- `sem_fp_checkpoint`: FP control/status and RFLAGS checkpoint restoration

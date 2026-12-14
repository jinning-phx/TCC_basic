# TCC Build and Validation Matrix

| Target | ISA | TCC protocol | Status |
|---|---|---|---|
| `build/X86_TCC_OPT/gem5.opt` | x86-64 | `TCC_OPT` | Shared-core regression passed at verified source commit `6f764d3` |
| `build/RISCV_TCC/gem5.opt` | RV64 | `TCC` | Built; expanded semantic suite passed |
| `build/RISCV_TCC_OPT/gem5.opt` | RV64 | `TCC_OPT` | Built; expanded semantic suite passed |
| `build/RISCV_TCC_ADAPT/gem5.opt` | RV64 | `TCC_ADAPT` | Built; expanded semantic suite passed |

Use the system Python configuration to avoid mixing the host Python installation
with Conda libraries:

```sh
nice -n 10 ionice -c 2 -n 7 \
    env PYTHON_CONFIG=/usr/bin/python3-config \
    scons build/RISCV_TCC_OPT/gem5.opt -j2
```

Do not set `LD_LIBRARY_PATH` to the Conda runtime when building gem5.

## RISC-V semantic tests

The expanded tests use static RV64 Linux-user ELF binaries compiled with
`-march=rv64gcv` and the instruction-form m5ops ABI:

```sh
tests/tcc_semantics/riscv/run_riscv_smoke.sh
```

Select a protocol binary with `GEM5_BIN`, or compare every built protocol with:

```sh
tests/tcc_semantics/riscv/run_riscv_matrix.sh
```

The suite checks:

1. begin/commit/abort, checkpoint restoration, read-your-writes, and ordered phases
2. FP and RVV checkpoint restoration under repeated conflicts
3. read-set and write-buffer overflow
4. partial-line, unaligned, and false-sharing stores
5. foreign-write, WAR, and WAW conflict handling
6. I/O permission and no-rollback behavior
7. deterministic randomized two-core transactions
8. LR/SC and AMO compatibility operations outside a transaction
9. two-core concurrent AMO serialization
10. transactional AMO old-value, private overlay, rollback, and representative RV64A operations
11. transactional LR/SC success, failure, abort, and two-core conflict serialization
12. all eight STAMP applications at 2, 4, 8, and 16 cores under all three protocols

The runner executes one simulator at a time at low CPU and I/O priority.

## x86 regression after the ISA split

The rebuilt x86 target passed:

- `sem_rmw`: transactional read-modify-write
- `sem_commit_wait`: two-core commit completion
- `sem_locked_rmw`: x86 locked RMW with speculative overlay and rollback
- `sem_fp_checkpoint`: FP control/status and RFLAGS checkpoint restoration

The final regression results are in
`results/riscv_final_6f764d3_20261214/x86/`.

## RISC-V application regression

All eight STAMP applications passed at 2, 4, 8, and 16 cores on all three
RISC-V protocols. The combined matrix has 104 data rows: 96 multi-core passes,
eight one-core references, and zero failures. Every 16-core point was checked
to have all 16 transaction sequencers active, and every matrix row used the
same source commit `6f764d3`. SSCA2 includes a compact-graph structure oracle
and deterministic outgoing-adjacency checksum.

The 16-core runs exposed a pending compatibility-write versus commit-token
serialization race on Bayes. Commit `382f4cb` fixed the shared sequencer path;
all matrix points were then rebuilt and rerun successfully from the final
verified source commit.
See [`RISCV_STAMP_SCALEOUT_20261213.md`](RISCV_STAMP_SCALEOUT_20261213.md)
and `results/riscv_final_6f764d3_20261214/README.md`.

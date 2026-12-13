# RISC-V TCC semantic tests

These tests exercise the RV64 ISA adaptation separately from the x86 semantic
suite.

The suite covers:

- inline TM pseudo operations, commit, abort, rollback and read-your-writes
- FP and RVV checkpoint restoration under repeated conflicts
- read-set and write-buffer overflow
- partial-line, unaligned and false-sharing stores
- foreign-write conflict detection
- `m5_tm_io_begin`, syscall-style permission, and no-rollback behavior
- ordered transactions and the public phase barrier API
- WAR/WAW conflicts and deterministic two-thread random transactions
- LR/SC and AMO compatibility operations outside transactions
- concurrent AMOs on one shared line
- explicit rejection of AMOs inside an active transaction

Use `riscv64-linux-gnu-gcc` in `PATH`, or set `RISCV_CROSS_COMPILE`. Then run:

```sh
tests/tcc_semantics/riscv/run_riscv_smoke.sh
```

Select another protocol build with:

```sh
GEM5_BIN=build/RISCV_TCC/gem5.opt \
    tests/tcc_semantics/riscv/run_riscv_smoke.sh
```

Compare all built RISC-V protocol variants with:

```sh
tests/tcc_semantics/riscv/run_riscv_matrix.sh
```

The script compiles with RV64GCV, disables compiler autovectorization, and runs
one simulator at a time at low priority. It checks statistics for overflow,
foreign-write doom, and conflict-abort paths in addition to guest PASS text.
RISC-V LR/SC and AMO inside an active TCC transaction remain an explicit
unsupported boundary; the negative test verifies that this access is rejected.

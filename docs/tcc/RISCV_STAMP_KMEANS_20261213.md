# RISC-V STAMP Kmeans Validation (2026-12-13)

## Purpose

This validation moves beyond directed microbenchmarks and checks that the
RISC-V TCC model can run a real transactional application through its commit,
conflict, rollback, and phase-barrier paths.

STAMP Kmeans was selected first because it has short transactions, a shared
parallel reduction, and deterministic output on a fixed input.

## Build and workload

The repository's TCC backend was cross-compiled as a static RV64GC ELF:

```text
stamp/kmeans/kmeans.tcc
SHA-256 9bc13157fb84f05e99abe42e6f97220cc0c4cb302a55ce0c2dcd51ccb62caa8a
```

The input is the official `color100` file with four fixed clusters:

```text
results/riscv_stamp_inputs/kmeans/color100
SHA-256 4996f8046896f0d0b6b00980369eb49b5f6144acf6ad4135de9574f294311092
```

The RISC-V backend uses only inline TM m5ops, so its application build does not
require `libm5.a`. `stamp/common/Makefile.tcc` now exposes `M5_LIBS` so the
library dependency can be omitted cleanly for this configuration.

## Method

The same binary and input were run with:

1. `RISCV_TCC_OPT`, one core, as the deterministic RISC-V reference;
2. `RISCV_TCC`, two cores;
3. `RISCV_TCC_OPT`, two cores;
4. `RISCV_TCC_ADAPT`, two cores.

All four emitted cluster-center lines were compared byte-for-byte. The
one-core run still executes the same TCC backend and transaction boundaries,
but has no cross-core conflicts.

## Results

| Target | Cores | `simTicks` | Commits | Aborts | Conflict aborts | Output |
|---|---:|---:|---:|---:|---:|---|
| `RISCV_TCC_OPT` | 1 | 4,058,489,500 | 402 | 0 | 0 | Reference |
| `RISCV_TCC` | 2 | 3,578,859,000 | 405 | 22 | 22 | Exact match |
| `RISCV_TCC_OPT` | 2 | 3,578,859,000 | 405 | 20 | 20 | Exact match |
| `RISCV_TCC_ADAPT` | 2 | 3,578,859,000 | 405 | 22 | 22 | Exact match |

The two-core runs completed under all three commit-arbitration variants. The
small abort-count difference between `TCC_OPT` and the other variants does not
change the committed result or simulated tick count for this input.

Results are stored in:

```text
results/riscv_stamp_kmeans_script_20261213_final/
```

The directory includes raw console logs, `stats.txt`, configuration files,
normalized output diffs, a summary table, and a build/input SHA-256 manifest.

## Scope

This closes the first real-application validation for the RISC-V TCC model. It
does not yet claim full STAMP coverage or RISC-V performance/WCL conclusions.
The remaining application work is to port additional representative STAMP
programs and repeat the same output-oracle procedure.

## Reproduction

```sh
tests/tcc_stamp/riscv/run_kmeans.sh
```

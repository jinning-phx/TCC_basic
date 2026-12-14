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

The same binary and input were run with `RISCV_TCC`, `RISCV_TCC_OPT`, and
`RISCV_TCC_ADAPT` at 2, 4, 8, and 16 cores. `RISCV_TCC_OPT` on one core
provided the deterministic reference.

All four emitted cluster-center lines were compared with an absolute tolerance
of `1e-5`; parallel floating-point reduction can change the final printed
digit. The one-core run still executes the same TCC backend and transaction
boundaries, but has no cross-core conflicts.

## Results

| Cores | `RISCV_TCC` | `RISCV_TCC_OPT` | `RISCV_TCC_ADAPT` |
|---:|---|---|---|
| 2 | PASS | PASS | PASS |
| 4 | PASS | PASS | PASS |
| 8 | PASS | PASS | PASS |
| 16 | PASS | PASS | PASS |

The one-core reference completed at 4,058,489,500 ticks with 402 commits.
Sixteen-core runs completed near 3.32B ticks with 447 commits and more than
1,700 conflict aborts. This demonstrates correctness under high contention but
is not a scalability-performance claim.

Results are stored in:

```text
results/riscv_stamp_final_589c0ba_20261213/representative/kmeans/
```

The directory includes raw console logs, `stats.txt`, configuration files,
normalized output diffs, a summary table, and a build/input SHA-256 manifest.
The complete 2/4/8/16-core Kmeans rows, including the 16-core rerun after the
Bayes-exposed sequencer fix in `382f4cb`, are consolidated in:

```text
results/riscv_stamp_uniform_2_4_8_16_382f4cb_20261214/
```

## Scope

This closes the first real-application validation for the RISC-V TCC model.
Full STAMP coverage is recorded in `RISCV_STAMP_SCALEOUT_20261213.md`; this
document does not make a RISC-V performance or WCL claim.

## Reproduction

```sh
tests/tcc_stamp/riscv/run_kmeans.sh
```

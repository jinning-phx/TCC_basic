# RISC-V Representative STAMP Matrix (2026-12-13; final update 2026-12-14)

## Scope

Four STAMP applications were cross-compiled as static RV64 TCC binaries and
validated across all three RISC-V commit-arbitration variants:

- Kmeans: shared parallel reduction with exact cluster-center comparison;
- Labyrinth: transactional path routing with application verification;
- Intruder: concurrent signature detection with attack-count oracle;
- Yada: transactional mesh refinement with final mesh validation.

This document records one half of the full RISC-V STAMP matrix. The other half,
including SSCA2, is covered by `run_scaleout.sh` and summarized in
`RISCV_STAMP_SCALEOUT_20261213.md`.

## Method

Each application was built from `stamp/common/Makefile.tcc` with the RISC-V
cross compiler and `M5_LIBS=` because the TCC backend uses only inline m5ops.

For each application:

1. `RISCV_TCC_OPT` on one core produced the reference behavior.
2. `RISCV_TCC`, `RISCV_TCC_OPT`, and `RISCV_TCC_ADAPT` ran on 2, 4, 8, and
   16 cores.
3. The application-specific oracle was checked.
4. Commits, aborts, conflict aborts, and `simTicks` were recorded.

Application-specific checks:

| Application | Oracle |
|---|---|
| Kmeans | all four cluster-center lines match the one-core reference within `1e-5` |
| Labyrinth | at least one path is routed and `Verification passed` |
| Intruder | generated attack count equals detected attack count |
| Yada | final mesh size 40, zero bad triangles, `Final mesh is valid` |

## Results

| App | 2 cores | 4 cores | 8 cores | 16 cores |
|---|---:|---:|---:|---:|
| Kmeans | PASS | PASS | PASS | PASS |
| Labyrinth | PASS | PASS | PASS | PASS |
| Intruder | PASS | PASS | PASS | PASS |
| Yada | PASS | PASS | PASS | PASS |

Every cell represents all three protocol variants. Exact commit, abort, and
tick counts are in the result `summary.tsv`.

One-core reference counts were:

| App | `simTicks` | Commits |
|---|---:|---:|
| Kmeans | 4,058,489,500 | 402 |
| Labyrinth | 650,153,500 | 10 |
| Intruder | 571,975,000 | 90 |
| Yada | 4,203,200,500 | 46 |

The protocol variants show small abort/timing differences but no change in any
application oracle.

## Evidence

```text
results/riscv_stamp_uniform_2_4_8_16_382f4cb_20261214/
results/riscv_stamp_16core_382f4cb_20261214/representative/
```

The 2/4/8-core rows come from
`results/riscv_stamp_final_589c0ba_20261213/representative/`; the 16-core rows
were rerun after commit `382f4cb`. The result directories contain raw consoles,
`stats.txt`, configuration files, build/input manifests, and normalized
application oracles.

## Reproduction

```sh
tests/tcc_stamp/riscv/run_representative.sh
```

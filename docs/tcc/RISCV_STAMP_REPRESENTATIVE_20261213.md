# RISC-V Representative STAMP Matrix (2026-12-13)

## Scope

Four STAMP applications were cross-compiled as static RV64 TCC binaries and
validated across all three RISC-V commit-arbitration variants:

- Kmeans: shared parallel reduction with exact cluster-center comparison;
- Labyrinth: transactional path routing with application verification;
- Intruder: concurrent signature detection with attack-count oracle;
- Yada: transactional mesh refinement with final mesh validation.

This is a representative application matrix, not yet a full eight-application
STAMP run.

## Method

Each application was built from `stamp/common/Makefile.tcc` with the RISC-V
cross compiler and `M5_LIBS=` because the TCC backend uses only inline m5ops.

For each application:

1. `RISCV_TCC_OPT` on one core produced the reference behavior.
2. `RISCV_TCC`, `RISCV_TCC_OPT`, and `RISCV_TCC_ADAPT` ran on two cores.
3. The application-specific oracle was checked.
4. Commits, aborts, conflict aborts, and `simTicks` were recorded.

Application-specific checks:

| Application | Oracle |
|---|---|
| Kmeans | all four cluster-center lines match the one-core reference exactly |
| Labyrinth | four paths routed and `Verification passed` |
| Intruder | generated attack count equals detected attack count |
| Yada | final mesh size 40, zero bad triangles, `Final mesh is valid` |

## Results

| App | Protocol | Cores | `simTicks` | Commits | Aborts | Conflict aborts | Result |
|---|---|---:|---:|---:|---:|---:|---|
| Kmeans | `TCC` | 2 | 3,578,859,000 | 405 | 22 | 22 | PASS |
| Kmeans | `TCC_OPT` | 2 | 3,578,859,000 | 405 | 20 | 20 | PASS |
| Kmeans | `TCC_ADAPT` | 2 | 3,578,859,000 | 405 | 22 | 22 | PASS |
| Labyrinth | `TCC` | 2 | 834,760,000 | 12 | 3 | 3 | PASS |
| Labyrinth | `TCC_OPT` | 2 | 834,760,000 | 12 | 3 | 3 | PASS |
| Labyrinth | `TCC_ADAPT` | 2 | 834,760,000 | 12 | 3 | 3 | PASS |
| Intruder | `TCC` | 2 | 517,013,000 | 91 | 6 | 6 | PASS |
| Intruder | `TCC_OPT` | 2 | 517,618,500 | 91 | 6 | 6 | PASS |
| Intruder | `TCC_ADAPT` | 2 | 517,013,000 | 91 | 6 | 6 | PASS |
| Yada | `TCC` | 2 | 4,239,275,000 | 51 | 6 | 6 | PASS |
| Yada | `TCC_OPT` | 2 | 4,239,275,000 | 51 | 6 | 6 | PASS |
| Yada | `TCC_ADAPT` | 2 | 4,239,275,000 | 51 | 6 | 6 | PASS |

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
results/riscv_stamp_representative_20261213_final/
```

The directory contains raw consoles, `stats.txt`, configuration files, build
logs, a combined `summary.tsv`, and binary/input SHA-256 manifests.

## Reproduction

```sh
tests/tcc_stamp/riscv/run_representative.sh
```

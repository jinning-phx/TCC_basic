# RISC-V STAMP Application Matrix (2026-12-13)

## Result

All eight STAMP applications passed their application oracle at 2, 4, and 8
cores on `TCC`, `TCC_OPT`, and `TCC_ADAPT`:

| Application | 2 cores | 4 cores | 8 cores | Oracle |
|---|---:|---:|---:|---|
| Bayes | PASS | PASS | PASS | exact score `-129.853317` |
| Genome | PASS | PASS | PASS | `Sequence matches gene: yes` |
| Intruder | PASS | PASS | PASS | detected attacks equal generated attacks |
| Kmeans | PASS | PASS | PASS | cluster centers within `1e-5` of 1-core |
| Labyrinth | PASS | PASS | PASS | application verification passed |
| SSCA2 | PASS | PASS | PASS | compact graph structure, counts, and adjacency checksum |
| Vacation | PASS | PASS | PASS | table check completed |
| Yada | PASS | PASS | PASS | final mesh valid, zero bad triangles |

Each cell represents all three protocol variants. Protocol selection does not
change any application oracle.

Kmeans was additionally validated at 16 cores on all three protocols. Its four
cluster centers matched the one-core reference within `1e-5`.

## Core-count rationale

- 2 cores validates basic cross-core conflict and rollback behavior.
- 4 cores checks that phase barriers, commit ordering, and fairness remain
  valid with more than one conflicting peer.
- 8 cores stresses higher conflict density and resource reuse.
- 16 cores was applied to Kmeans as a representative high-contention point; it
  is not yet claimed for every application.

## SSCA2 correctness repair

The earlier `sysmalloc` failure was an SSCA2 source defect, not an RTL, glibc,
or TCC-model limitation. Three independent application bugs were fixed:

1. The small-scale edge arrays used empirical estimates. Inter-clique
   generation can append
   `2 * MAX_PARAL_EDGES * TOT_VERTICES * ceil(log2(TOT_VERTICES))` edges, so the
   partial and merged arrays now use conservative checked bounds.
2. The parallel vertex-count reduction wrote `max(local, global) + 1` on every
   update. It now performs a pure maximum reduction and adds one only after the
   global reduction.
3. The parallel exclusive prefix scan omitted the last element of every
   non-final chunk. It now includes that element in the local chunk total.

The scale-8 workload was then validated by both the TCC application oracle and
an AddressSanitizer build. All ten final runs (one core reference plus three
protocols at 2, 4, and 8 cores) report:

```text
vertices=256 edges=1516 directed=900 implied=564
in_total=564 out_checksum=d8fe7f6f6008bc8b
```

This checks graph size, compact-graph totals, monotone prefix indexes,
endpoint ranges, and a deterministic outgoing-adjacency checksum.

## Evidence

- Consolidated eight-application index:
  `results/riscv_stamp_full_matrix_13855bd_20261213/`
- Representative application matrix:
  `results/riscv_stamp_representative_8core_20261213/`
- Bayes/Genome/Vacation scale-out:
  `results/riscv_stamp_scaleout_20261213/`
- SSCA2 three-protocol matrix:
  `results/riscv_stamp_ssca2_matrix_final_13855bd_20261213/`
- Kmeans through 16 cores:
  `results/riscv_stamp_kmeans_16core_runner_20261213/`

Each result set contains raw consoles, `stats.txt`, configuration files,
summary tables, and binary/input manifests.

## Reproduction

```sh
tests/tcc_stamp/riscv/run_representative.sh
tests/tcc_stamp/riscv/run_scaleout.sh
tests/tcc_stamp/riscv/run_kmeans.sh
```

`run_representative.sh` covers Kmeans, Labyrinth, Intruder, and Yada.
`run_scaleout.sh` covers Bayes, Genome, SSCA2, and Vacation. Together they cover
all eight applications. A single scale-out application can be selected with,
for example:

```sh
RISCV_STAMP_APPS=ssca2 tests/tcc_stamp/riscv/run_scaleout.sh
```

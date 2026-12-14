# RISC-V STAMP Application Matrix (final same-SHA run 2026-12-14)

## Result

All eight STAMP applications passed their application oracle at 2, 4, 8, and
16 cores on `TCC`, `TCC_OPT`, and `TCC_ADAPT`:

| Application | 2 cores | 4 cores | 8 cores | 16 cores | Oracle |
|---|---:|---:|---:|---:|---|
| Bayes | PASS | PASS | PASS | PASS | exact score `-129.853317` |
| Genome | PASS | PASS | PASS | PASS | `Sequence matches gene: yes` |
| Intruder | PASS | PASS | PASS | PASS | detected attacks equal generated attacks |
| Kmeans | PASS | PASS | PASS | PASS | cluster centers within `1e-5` of 1-core |
| Labyrinth | PASS | PASS | PASS | PASS | application verification passed |
| SSCA2 | PASS | PASS | PASS | PASS | compact graph structure, counts, and adjacency checksum |
| Vacation | PASS | PASS | PASS | PASS | table check completed |
| Yada | PASS | PASS | PASS | PASS | final mesh valid, zero bad triangles |

Each cell represents all three protocol variants. Protocol selection does not
change any application oracle.

The final matrix contains 104 rows: 96 multi-core passes, eight one-core
references, and no failures. Every 16-core point confirms that all 16
transaction sequencers executed at least one commit. All 104 rows were
generated from source commit `6f764d3`, tagged
`riscv-tcc-verified-20261214`.

## Core-count rationale

- 2 cores validates basic cross-core conflict and rollback behavior.
- 4 cores checks that phase barriers, commit ordering, and fairness remain
  valid with more than one conflicting peer.
- 8 cores stresses higher conflict density and resource reuse.
- 16 cores applies the same standard to all eight applications and all three
  protocols, rather than using one application as a representative point.

The 16-core Bayes runs exposed a race between an in-flight compatibility write
and another core's commit-token acquisition. Commit `382f4cb` adds pending
compatibility-write tracking and token-acquisition serialization. All 24
sixteen-core application/protocol points, and the complete 104-row matrix, pass
after the fix from the final verified source commit.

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
an AddressSanitizer build. All 13 final runs (one core reference plus three
protocols at 2, 4, 8, and 16 cores) report:

```text
vertices=256 edges=1516 directed=900 implied=564
in_total=564 out_checksum=d8fe7f6f6008bc8b
```

This checks graph size, compact-graph totals, monotone prefix indexes,
endpoint ranges, and a deterministic outgoing-adjacency checksum.

## Evidence

- Combined uniform matrix:
  `results/riscv_final_6f764d3_20261214/matrix_summary.tsv`
- Source/binary/input provenance:
  `results/riscv_final_6f764d3_20261214/final_manifest.txt`
- Representative raw evidence:
  `results/riscv_final_6f764d3_20261214/stamp/representative/`
- Scale-out raw evidence:
  `results/riscv_final_6f764d3_20261214/stamp/scaleout/`

The final directory contains `matrix_summary.tsv`, `core_activity.tsv`,
`final_manifest.txt`, and a README. Raw result sets contain consoles,
`stats.txt`, configuration files, and per-run manifests. The combined summary
has 104 data rows: 96 multi-core passes, eight one-core references, and zero
failures.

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

# RISC-V STAMP Scale-out Matrix (2026-12-13)

## Result

Seven of the eight STAMP applications passed their application oracle at 2, 4,
and 8 cores on `TCC`, `TCC_OPT`, and `TCC_ADAPT`:

| Application | 2 cores | 4 cores | 8 cores | Oracle |
|---|---:|---:|---:|---|
| Bayes | PASS | PASS | PASS | exact score `-129.853317` |
| Genome | PASS | PASS | PASS | `Sequence matches gene: yes` |
| Intruder | PASS | PASS | PASS | detected attacks equal generated attacks |
| Kmeans | PASS | PASS | PASS | cluster centers within `1e-5` of 1-core |
| Labyrinth | PASS | PASS | PASS | application verification passed |
| Vacation | PASS | PASS | PASS | table check completed |
| Yada | PASS | PASS | PASS | final mesh valid, zero bad triangles |

Kmeans was additionally validated at 16 cores on all three protocols. Its four
cluster centers matched the one-core reference within `1e-5`.

## Core-count rationale

- 2 cores validates basic cross-core conflict and rollback behavior.
- 4 cores checks that phase barriers, commit ordering, and fairness remain
  valid with more than one conflicting peer.
- 8 cores stresses higher conflict density and resource reuse.
- 16 cores was applied to Kmeans as a representative high-contention point; it
  is not yet claimed for every application.

## SSCA2 status

SSCA2 currently does not complete on the RISC-V SE/toolchain path. At scale 8
and 10 it aborts in glibc with a `sysmalloc` heap assertion before producing
the application result.

The failure is not specific to the TCC model: the same SSCA2 source was built
as a sequential RISC-V binary without TCC pseudo operations and still produced
the identical heap assertion under a non-Ruby `AtomicSimpleCPU` run.

Evidence:

```text
results/riscv_stamp_remaining_20261213/ssca2_s8_p1_test/
results/riscv_ssca2_seq_debug_20261213/
```

SSCA2 is therefore tracked as an application/toolchain port gap, not counted as
a TCC semantic failure and not claimed as passing evidence.

## Evidence

- Representative application matrix:
  `results/riscv_stamp_representative_8core_20261213/`
- Bayes/Genome/Vacation scale-out:
  `results/riscv_stamp_scaleout_20261213/`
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

These cover the seven working applications. SSCA2 requires a separate RISC-V
toolchain/glibc compatibility investigation before it can join the matrix.

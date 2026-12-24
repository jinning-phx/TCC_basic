# RISC-V STAMP application validation

`run_kmeans.sh` cross-builds the repository's STAMP Kmeans TCC backend for
RV64 and validates it against a deterministic one-core reference.

The workload is the official `color100` input with four clusters. The script
runs:

- one `TCC_OPT` core as the RISC-V output reference;
- 2, 4, 8, and 16 cores on `TCC`, `TCC_OPT`, and `TCC_ADAPT`;
- comparison of all four cluster-center lines within `1e-5`;
- transaction, rollback, conflict, and `simTicks` accounting.

Run:

```sh
tests/tcc_stamp/riscv/run_kmeans.sh
```

Run the combined representative matrix:

```sh
tests/tcc_stamp/riscv/run_representative.sh
```

The combined runner covers Kmeans, Labyrinth, Intruder, and Yada on one core
and on all three protocol variants at 2, 4, 8, and 16 cores. Each application uses
its own output or completion oracle.

Run the Bayes/Genome/SSCA2/Vacation scale-out matrix:

```sh
tests/tcc_stamp/riscv/run_scaleout.sh
```

Those applications pass at 2, 4, 8, and 16 cores on all three protocols.
SSCA2's oracle checks graph totals, prefix indexes, endpoint ranges, and a
deterministic outgoing-adjacency checksum.

Both combined runners default to `RISCV_STAMP_CPUS="2 4 8 16"` and write a
`summary.tsv` under the output directory passed as their first argument. If no
argument is given, the runner creates a timestamped directory below `results/`.

Set `RISCV_STAMP_APPS` to run a subset:

```sh
RISCV_STAMP_APPS=ssca2 tests/tcc_stamp/riscv/run_scaleout.sh
```

Together, `run_representative.sh` and `run_scaleout.sh` cover all eight STAMP
applications.

The RISC-V STAMP build does not require `libm5.a`: all TM operations used by
the TCC backend are inline m5ops.

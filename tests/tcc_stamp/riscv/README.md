# RISC-V STAMP application validation

`run_kmeans.sh` cross-builds the repository's STAMP Kmeans TCC backend for
RV64 and validates it against a deterministic one-core reference.

The workload is the official `color100` input with four clusters. The script
runs:

- one `TCC_OPT` core as the RISC-V output reference;
- two cores on `TCC`, `TCC_OPT`, and `TCC_ADAPT`;
- exact comparison of all four cluster-center lines;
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
and on all three two-core protocol variants. Each application uses its own
output or completion oracle.

The RISC-V STAMP build does not require `libm5.a`: all TM operations used by
the TCC backend are inline m5ops.

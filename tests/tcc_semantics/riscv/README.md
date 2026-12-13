# RISC-V TCC smoke tests

These tests exercise the RV64 ISA adaptation separately from the x86 semantic
suite.

`riscv_tm_smoke` checks inline TM pseudo operations, checkpoint/rollback,
read-your-writes, and private-store commit. `riscv_atomic` checks the
compatibility path for LR/SC and AMO outside a transaction.
`riscv_atomic_mp` stresses concurrent AMOs on one cache line across two cores.
`riscv_conflict` runs two cloned RV64 threads through competing transactions
and verifies checkpoint restoration and commit serialization.

Use `riscv64-linux-gnu-gcc` in `PATH`, or set `RISCV_CROSS_COMPILE`. Then run:

```sh
tests/tcc_semantics/riscv/run_riscv_smoke.sh
```

The script runs one simulator at a time at low priority. RISC-V LR/SC and AMO
inside an active TCC transaction remain an explicit unsupported boundary; the
current TCC write buffer has no rollback mechanism for an AMO already applied
by the base sequencer.

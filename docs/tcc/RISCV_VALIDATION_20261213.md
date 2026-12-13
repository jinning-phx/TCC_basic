# RISC-V TCC Validation (2026-12-13)

## Build matrix

All three RISC-V TCC protocol variants were built with gem5 25.1.0.1. Each
binary reports `RUBY = True`, `USE_RISCV_ISA = True`, and
`USE_X86_ISA = False`; only its selected protocol flag is enabled.

| Target | Protocol | Result |
|---|---|---|
| `build/RISCV_TCC/gem5.opt` | `TCC` | PASS |
| `build/RISCV_TCC_OPT/gem5.opt` | `TCC_OPT` | PASS |
| `build/RISCV_TCC_ADAPT/gem5.opt` | `TCC_ADAPT` | PASS |

The final links used low-memory gold linker settings to limit host resource
pressure. The only reported configuration warnings were optional missing HDF5
C++ and Capstone development headers.

## Runtime tests

The expanded suite contains 19 semantic scenarios and runs one simulator at a
time. Test binaries are static RV64 ELF files compiled with `-march=rv64gcv`
and use the instruction-form m5op ABI from
`util/m5/src/abi/riscv/m5op.S`.

| Area | Tests | What is checked |
|---|---|---|
| TM lifecycle | `riscv_tm_smoke`, `riscv_order_phase`, `riscv_phase_api` | begin, commit, abort, checkpoint, read-your-writes, ordered phases, and phase barriers |
| Checkpoint state | `riscv_fp_checkpoint`, `riscv_vector_checkpoint` | integer, FP, `frm`, integer PC, and RVV register/control-state restoration under conflicts |
| Capacity and lines | `riscv_read_overflow`, `riscv_write_overflow`, `riscv_partial_line` | read-set and write-buffer overflow, partial-line writes, unaligned writes, and false sharing |
| Conflict and order | `riscv_foreign_write`, `riscv_waw_war`, `riscv_random_txn`, `riscv_conflict` | foreign-write doom, WAR/WAW resolution, deterministic randomized transactions, rollback, and commit serialization |
| I/O | `riscv_io_begin`, `riscv_io_begin_mp` | permission before input, syscall-style behavior, and no rollback after I/O |
| Transactional atomics | `riscv_atomics_in_txn`, `riscv_atomics_in_txn_mp`, `riscv_lrsc_in_txn_mp` | private AMO execution, old-value return, abort rollback, AMO and LR/SC conflict serialization |
| Compatibility atomics | `riscv_atomic`, `riscv_atomic_mp` | single- and two-core LR/SC and AMO execution outside a transaction |

Independent suite results:

- `results/riscv_tcc_atomics_matrix_20261213_r2/RISCV_TCC`: PASS
- `results/riscv_tcc_atomics_matrix_20261213_r2/RISCV_TCC_OPT`: PASS
- `results/riscv_tcc_atomics_matrix_20261213_r2/RISCV_TCC_ADAPT`: PASS

Counter checks confirm that the tests exercise the intended paths rather than
only printing guest `PASS` text:

- read-set overflow: 1 recorded overflow
- write-buffer overflow: 1 recorded overflow
- foreign-write conflict: 1 recorded doom event
- FP and RVV rollback tests: 199 conflict aborts each
- transactional AMO suite: 11 issued AMOs in the single-core test
- two-core AMO conflict test: 255 issued attempts, including rollbacks
- two-core LR/SC conflict test: 254 issued LR operations, including restarts

## Transactional RV64A behavior

AMOs inside a transaction execute against the committed value plus the
transaction's write-buffer overlay. Their old value returns to the CPU, while
the new value remains private until commit and disappears on abort. Transaction
conflicts therefore roll back both the AMO and surrounding transaction writes.

LR participates in read-set validation. A successful SC becomes an ordinary
private TCC store after the ISA reservation check; a failed SC produces no
memory request. The single-core test covers AMO old-value/overlay/abort,
bitwise and min/max operations, successful and failed SC, and abort after SC.
The two-core tests cover conflicting AMO and LR/SC commits.

## Application-level validation

All eight STAMP applications were cross-compiled as static RV64 TCC binaries
and passed their application oracles on all three protocol variants at 2, 4,
and 8 cores:

- Bayes: exact score match against the one-core reference;
- Genome: exact gene reconstruction;
- Intruder: detected attacks equal generated attacks;
- Kmeans: cluster centers match within floating-point tolerance;
- Labyrinth: application path verification passed;
- SSCA2: graph totals, prefix indexes, endpoint ranges, and deterministic
  outgoing-adjacency checksum match the one-core reference;
- Vacation: table invariants passed;
- Yada: final mesh valid with zero bad triangles.

Kmeans also passed all three protocols at 16 cores.

Detailed evidence and counts are in
[RISCV_STAMP_SCALEOUT_20261213.md](RISCV_STAMP_SCALEOUT_20261213.md).
The representative four-application record is in
[RISCV_STAMP_REPRESENTATIVE_20261213.md](RISCV_STAMP_REPRESENTATIVE_20261213.md).
The focused Kmeans record is in
[RISCV_STAMP_KMEANS_20261213.md](RISCV_STAMP_KMEANS_20261213.md).

The earlier SSCA2 `sysmalloc` assertion was traced to underestimated edge-array
capacity plus two parallel reduction/scan defects in the application source.
The fixes and final evidence are documented in
[RISCV_STAMP_SCALEOUT_20261213.md](RISCV_STAMP_SCALEOUT_20261213.md).

## Reproduction

```sh
GEM5_BIN="$PWD/build/RISCV_TCC_OPT/gem5.opt" \
    nice -n 19 tests/tcc_semantics/riscv/run_riscv_smoke.sh \
    results/riscv_tcc_atomics_in_txn_20261213_latest

nice -n 19 tests/tcc_semantics/riscv/run_riscv_matrix.sh \
    results/riscv_tcc_atomics_matrix_20261213_r2

tests/tcc_stamp/riscv/run_kmeans.sh
tests/tcc_stamp/riscv/run_representative.sh
tests/tcc_stamp/riscv/run_scaleout.sh
```

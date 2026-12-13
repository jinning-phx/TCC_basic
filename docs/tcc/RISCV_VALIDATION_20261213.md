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

The expanded suite contains 17 semantic scenarios and runs one simulator at a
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
| Compatibility atomics | `riscv_atomic`, `riscv_atomic_mp` | single- and two-core LR/SC and AMO execution outside a transaction |
| Explicit rejection | `riscv_atomic_in_txn_negative` | AMO inside an active transaction terminates with the documented rejection instead of silently violating rollback semantics |

Independent suite results:

- `results/riscv_tcc_expanded_20261213_tcc_r2`: PASS
- `results/riscv_tcc_expanded_20261213_r2`: PASS
- `results/riscv_tcc_expanded_20261213_adapt`: PASS

The full comparison matrix is in `results/riscv_tcc_matrix_20261213/`; all
three protocol directories passed. Counter checks confirm that the tests
exercise the intended paths rather than only printing guest `PASS` text:

- read-set overflow: 82,904-82,905 recorded overflows
- write-buffer overflow: 1 recorded overflow
- foreign-write conflict: 20 recorded doom events
- FP and RVV rollback tests: 199 conflict aborts each

## Explicit boundary

RISC-V LR/SC, AMO, and swap operations inside an active TCC transaction remain
unsupported. They are supported on the nontransactional compatibility path.
This boundary is enforced rather than silently permitting an operation whose
value the base sequencer would apply before TCC could roll it back.

## Reproduction

```sh
GEM5_BIN="$PWD/build/RISCV_TCC_ADAPT/gem5.opt" \
    nice -n 19 tests/tcc_semantics/riscv/run_riscv_smoke.sh \
    results/riscv_tcc_expanded_20261213_adapt

nice -n 19 tests/tcc_semantics/riscv/run_riscv_matrix.sh \
    results/riscv_tcc_matrix_20261213
```

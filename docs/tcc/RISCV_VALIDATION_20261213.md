# RISC-V TCC Validation (2026-12-13)

## Build

Built target: `build/RISCV_TCC_OPT/gem5.opt`

Verified build metadata:

```text
gem5 version 25.1.0.1
PROTOCOL = TCC_OPT
RUBY = True
RUBY_PROTOCOL_TCC_OPT = True
USE_RISCV_ISA = True
USE_X86_ISA = False
```

The final link used low-memory gold linker settings to reduce host resource
pressure.

## Runtime tests

Results are stored in
`results/riscv_tcc_smoke_20261213_r3/`.

| Test | Result | What it checks |
|---|---|---|
| `riscv_tm_smoke` | PASS | inline begin/commit/abort, checkpoint, read-your-writes, private store |
| `riscv_atomic` | PASS | single-core LR/SC compare-exchange and AMOADD.D |
| `riscv_atomic_mp` | PASS | two-core concurrent AMOs on one clean TCC line |
| `riscv_conflict` | PASS | two-core conflicting transactions, rollback, and commit serialization |

Observed statistics:

- `riscv_tm_smoke`: one successful TCC commit, zero conflict aborts
- `riscv_conflict`: 32 commits per core and 31/32 conflict aborts
- `riscv_atomic_mp`: 1,186 and 1,184 nontransactional compatibility writes
  recorded by the two TCC sequencers

The RISC-V test binaries are static RV64 ELF files and use the instruction-form
m5op ABI from `util/m5/src/abi/riscv/m5op.S`.

## Explicit boundary

RISC-V LR/SC, AMO, and swap operations inside an active TCC transaction remain
unsupported. They are supported on the nontransactional compatibility path.
This is enforced rather than silently permitting an operation whose value the
base sequencer would apply before TCC could roll it back.

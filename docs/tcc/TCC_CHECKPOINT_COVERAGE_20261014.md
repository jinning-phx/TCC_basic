# TCC Checkpoint Dynamic-Coverage Report (2026-10-14)

## Scope

This report distinguishes three different claims:

1. a field is present in the checkpoint implementation;
2. a test actually changes that field before an abort;
3. the test observes the transaction-start value after retry.

Only fields satisfying both (2) and (3) count as dynamically covered.
The audited implementation baseline before this test change is `42553bf` on
branch `tcc-v25-migration`.

## Implementation inventory

`TmRegisterCheckpoint` saves the PC and ordinary register classes.  On x86 it
also saves RFLAGS and the explicit user-visible MiscReg whitelist:

`X87Top`, `Fcw`, `Fsw`, `Ftw`, `Mxcsr`, `Fiseg`, `Fioff`, `Foseg`, `Fooff`,
`Fop`, `FsBase`, and `GsBase`.

This is an implementation inventory, not by itself a correctness result.

## Directed dynamic evidence

| Checkpoint state | Directed test | Poison/activation oracle | Restore oracle | Status |
|---|---|---|---|---|
| PC and ordinary/fixed registers | `tcc_checkpoint_restore` | conflicting transaction changes execution/register state | retry follows the transaction restart path with expected fixed-register result | PASS |
| MXCSR, FCW, RFLAGS | `tcc_sem_fp_checkpoint` | truncation-mode poison plus an instruction-unreachable RFLAGS sentinel | first observation after retry equals the saved clean image | PASS |
| X87Top, FSW, FTW, FOP, Fioff, Fiseg, Fooff, Foseg | `tcc_x87_env_checkpoint` | `FLDENV` loads explicit poison values, `FLDZ` changes TOP, and `FXSAVE` proves every claimed field changed | first `FXSAVE` after every retry exactly equals the transaction-start image | PASS, 3/3 repetitions |
| FsBase, GsBase | `tcc_segment_base_checkpoint` | `arch_prctl` injects distinct bases and real `%fs:0`/`%gs:0` loads prove both effective bases changed | first segment-relative loads after every retry observe the transaction-start probes | PASS, 3/3 repetitions |

The x87 test deliberately fails with `NO-POISON` diagnostics if an instruction
does not actually activate a claimed field.  This prevents a false PASS caused
by comparing fields that never changed.

Dynamic whitelist coverage is therefore **13/13 fields**.  The segment-base
test uses `arch_prctl` only to inject register values because this gem5 version
does not implement user-mode FSGSBASE instructions.  It does not claim that
arbitrary syscall effects are transactional or rollback-safe.

## Reproduced results

Configuration shared by all runs:

- binary: `build/X86_TCC/gem5.opt`;
- CPU: `TimingSimpleCPU`;
- cores: 2;
- memory system: Ruby TCC;
- mode: syscall emulation;
- tests: statically linked, libc-free x86 binaries.

| Run | Exit | PASS marker | Commit grants | Conflict aborts |
|---|---:|---:|---:|---:|
| `x87_rep1` | 0 | yes | 5 | 3 |
| `x87_rep2` | 0 | yes | 5 | 3 |
| `x87_rep3` | 0 | yes | 5 | 3 |
| `segment_base_rep1` | 0 | yes | 5 | 3 |
| `segment_base_rep2` | 0 | yes | 5 | 3 |
| `segment_base_rep3` | 0 | yes | 5 | 3 |
| `sem_fp_checkpoint` | 0 | yes | 5 | 4 |
| `checkpoint_restore` | 0 | yes | 2 | 1 |

Results root:

`/home/bxcui/gem5/benchmarks/results/tcc_checkpoint_extension_20261014/regression`

The new tests were also inserted into
`util/tcc_experiments/run_tcc_minimal_semantics.sh`.  A one-repetition run of
the complete script passed **16/16 tests** with suite exit status 0.  Its
results are under:

`/home/bxcui/gem5/benchmarks/results/tcc_minimal_semantics_20261014_checkpoint_13of13`

The conflict-abort counters are important: they show that these are rollback
tests, not merely save/load self-tests that happen to terminate successfully.

## Conclusion and next action

The current evidence supports PC, ordinary registers, RFLAGS, all 12 fields in
the explicit user-visible x86 MiscReg whitelist, and their effective FS/GS
addressing behavior across a real conflict-abort-retry path.  It does not
support a blanket claim that privileged or unlisted x86 MiscReg state is
rollback-safe.

The next smallest correctness task is extending whole-address traces to include
nontransactional writes, followed by the remaining STAMP workloads.

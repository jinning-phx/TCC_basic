# TCC semantic-branch integration (2026-10-24)

This integration branch starts at `tcc-v25-migration` (`be0c69f`) and
selectively imports `tcc-jinning-261024` (`b2d3fe3`). It is not a wholesale
replacement of either implementation.

## Ownership of the merged model

- The existing Ruby `TCC-cache` / `TCC-dir` protocol, `TCCSequencer` commit
  state machine, `RubySystem` arbiter, collect/publish/release messages, and
  acknowledgement paths remain authoritative. The semantic branch's direct
  physical-memory write and direct callback-broadcast commit path are not
  imported, because they would bypass those paths and change timing semantics.
- The semantic branch's `tests/tcc_semantics` cases are imported as independent
  correctness probes. A test is not considered passing merely because it
  compiles; each case must be rerun against this branch's freshly built gem5.
- Existing pseudo-op numbers are ABI: `M5OP_TM_RESTART` remains `0x60`. The
  semantic branch used `0x60` for `TM_IO_BEGIN` and moved restart to `0x61`.
  The merged `TM_IO_BEGIN` uses `0x61`; old restart binaries retain their
  meaning.

## Semantic mapping and merge gates

| Requirement | Current integration action | Required evidence |
| --- | --- | --- |
| P-1 to P-6, P-9: private writes, ordered commit, read-set violation | Retain main Ruby commit path | Existing TCC microbenchmarks plus imported `sem_rmw`, `sem_waw_war`, `sem_commit_wait` |
| P-7/P-8: ordered phases | Retain `tmBeginOrdered` and ordered phase arbitration | `sem_order_phase` |
| P-10/D-2: CPU checkpoint including x86 state | Retain main `TmRegisterCheckpoint` | `sem_fp_checkpoint` |
| P-12/D-3: input and syscall gateway | I/O gate acquires commit permission before an SE syscall; functional syscall reads overlay the caller's private bytes, and writes update Ruby copies as well as physical memory | `sem_io_begin`, `sem_io_begin_mp`, `sem_io_auto`, reduced `sem_syscall_pseudo_overflow` |
| P-13: overflow | Retain main capacity handling | `sem_read_overflow`, `sem_write_overflow`, `sem_write_overflow_mp` |
| M-1: x86 locked RMW inside transaction | Map locked read to speculative load and locked write to private store | `sem_locked_rmw` |
| D-4: nontransactional foreign write | Completed Ruby writes bump the line version and doom active remote readers | `sem_foreign_write` and `m_tcc_foreign_write_dooms` |
| M-2/M-4: mapped input and partial lines | Retain main access path; mirror file-backed mmap page fills without treating them as irrevocable syscalls | `sem_mmap_*`, `sem_partial_line` |

## Verified on this integration branch

Build: `LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib:$LD_LIBRARY_PATH scons
--ignore-style build/X86_TCC/gem5.opt -j8` completed successfully with gem5
25.1.0.1. Every run below used `configs/deprecated/example/se.py --ruby
--cpu-type=TimingSimpleCPU --tcc-event-driven-commit`, an output directory
under `results/merge_20261024/`, and a freshly built test binary. PASS is
the guest result, not merely gem5's process exit status.

| Test | Cores | Outcome / key observation |
| --- | ---: | --- |
| `sem_rmw` | 2 | PASS, ordinary transactional RMW |
| `sem_locked_rmw` | 2 | PASS, 20+20 transaction smoke, x86 locked RMW remains private |
| `sem_fp_checkpoint` | 2 | PASS, MXCSR/FCW/RFLAGS restored after rollback |
| `sem_foreign_write` | 2 | PASS, victim `m_tcc_foreign_write_dooms=1`, `m_tm_remote_conflicts=1` |
| `sem_io_begin` / `sem_io_begin_mp` | 1 / 2 | PASS, explicit permission and remote wait |
| `sem_io_auto` | 1 | PASS, original same-line syscall-output/transaction-store test |
| `sem_s12_permission` | 2 | PASS at `-DTXNS=30`; protected core: 30 commits, 0 aborts; competing core: 30 commits, 28 aborts |
| `sem_syscall_pseudo_overflow` | 2 | PASS at `-DTXNS=5 -DCHILD_TXNS=10`; pathname is built speculatively before `open` |
| `sem_order_phase` / `sem_read_overflow` / `sem_partial_line` | 2 / 1 / 2 | PASS |
| `sem_mmap_io` / `sem_mmap_store` / `sem_mmap_replay` | 1 / 1 / 2 | PASS, mapped input, aborted mapped store, and replay after rollback |
| `sem_write_overflow` | 1 | PASS at `-DLINES=8 --tcc-write-buffer-bytes=256`; one actual overflow and one commit |

The default `sem_write_overflow` (256 lines, 8 KiB capacity) did not finish
within a 120-second cap. The original full-size syscall test also exceeded a
180-second cap before the private-input fix; its reduced form passed after the
fix. Neither full-size result is counted as PASS. Logs and `stats.txt` remain
in `results/merge_20261024/` and adjacent `results/merge_20261024_*.log`.

The SE syscall gate is a deliberate *irrevocable transaction* choice: it
holds commit permission through the external effect and final commit. The
paper also discusses a pseudo-overflow/transaction-boundary treatment of
system calls; this implementation is not a literal instruction-by-instruction
copy of that alternative. Full-system interrupts, MMIO and other untested semantic
cases remain outside this merge's demonstrated scope. The semantic checklist
is specification input, not a claim of formal equivalence to every paper
detail.

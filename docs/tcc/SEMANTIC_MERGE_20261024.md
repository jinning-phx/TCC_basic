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
| P-13: overflow | Two-level read tracking and overflow permission are integrated. Write overflow also holds the TCC data-request path until release, but true write-through and bounded write-buffer reclamation are **not yet integrated**. | `sem_read_overflow` (including a non-overflow victim control), `sem_write_overflow`, `sem_write_overflow_mp` plus the remote-blocked statistic |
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
| `sem_syscall_pseudo_overflow` | 2 | PASS at the full default 60/200 counts after the private-input fix; core 0 recorded 60 I/O-serialized commits, core 1 recorded 200 commits and 14 aborts |
| `sem_order_phase` / `sem_read_overflow` / `sem_partial_line` | 2 / 1 / 2 | PASS |
| `sem_mmap_io` / `sem_mmap_store` / `sem_mmap_replay` | 1 / 1 / 2 | PASS, mapped input, aborted mapped store, and replay after rollback |
| `sem_write_overflow` | 1 | PASS at the full default 256 lines and 8 KiB capacity with 1024 directory TBEs; one actual overflow and one commit |
| `sem_write_overflow_small_directory` | 1 | Expected fail-fast control with 256 directory TBEs: explicit 257-line versus 248-line collect-capacity error before commit data is sent; no timeout |
| `sem_random_txn` | 2 | PASS at `-DTXNS=80`; each core committed 80, with 42 and 74 conflict aborts |
| `sem_false_violation` / `_ctl` | 2 / 2 | PASS at `-DROUNDS=200`; same-line reader had 200 conflict aborts, separate-line control had zero |
| `sem_commit_wait` / `sem_waw_war` | 2 / 2 | PASS at `-DTXNS=80`; exact final values and 80 commits per core |

The original default `sem_write_overflow` stalled because it produced 257
write-set lines while gem5's default directory had only 256 transient entries.
The collect phase retained 256 entries and could not acknowledge the last
line. The exact boundary was reproduced: `-DLINES=255` (256 collected lines)
passed, while `-DLINES=256` (257 collected lines) timed out; overriding the
directory to 512 TBEs made the full case PASS. The TCC configuration now
defaults to 1024 directory TBEs (`--tcc-directory-tbes`) and reserves at least
8 entries for ordinary requests. A transaction exceeding the remaining collect
capacity fails explicitly *before* sending commit data rather than hanging.
This is a declared finite modeling limit, not a claim that arbitrarily large
overflow transactions are supported. The full-size syscall test likewise
passes after the private-input fix. Logs and `stats.txt` remain in
`results/merge_20261024/` and adjacent `results/merge_20261024_*.log`.
The random, false-violation, commit-wait and WAR/WAW tests above are
short-scale regressions; their full default counts remain to be run.

The 2026-10-25 P-13 integration adds a primary read set plus equally sized
victim set. With `LINES=250`, 251 tracked lines fit without an overflow; the
default 512-line case exhausts both levels and records one read overflow.
The write-overflow two-core test records a blocked remote CPU data request
(`m_tcc_network_blocked_requests=1`) and later terminates after the hold is
released. This proves ingress blocking/wakeup, **not** physical write-through.
The currently merged writer still retains buffered bytes and uses the ordinary
Ruby collect/publish/release protocol. It must not be described as a complete
implementation of the paper's write-through overflow rule; the semantic
branch's direct physical-memory writes are not imported because that would
bypass Ruby messages and could leave irreversible writes after rollback.

The network-hold retry path has an additional cross-layer regression: a
conflict abort can clear `m_network_waiting` while RubyPort still has a
rejected CPU request in its retry list. Network release now sends retries
unconditionally; RubyPort itself no-ops when no port is stalled. With a
64-byte write buffer, the two-core random test previously timed out even
at one transaction per core. After the fix, the four-transaction-per-core
test passes with 4+4 commits, 7 blocked requests, 3 conflict aborts, and
correct final counters. `run_merge_short.sh` includes this exact stress
case and passed on 2026-10-25; results are in
`results/tcc_merge_short.DE33Jta/` (local remote-host evidence).

To reproduce the five two-core short regressions, the full one-core write
overflow case, and its deliberately undersized-directory negative control
with fresh output directories:

```sh
export LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib:${LD_LIBRARY_PATH:-}
M5_BUILD=/home/bxcui/gem5/gem5_v25_tcc/util/m5/build/x86/out \
  bash tests/tcc_semantics/run_merge_short.sh
```

The script compiles the five two-core tests at 80 transactions per core
(200 rounds for false violation), checks guest PASS/FAIL and the
same-line-versus-separate-line abort statistics, then verifies that the
full-size write overflow commits and the small-directory control fails fast
with an explicit capacity error. It prints its unique output directory. It
does not run the full default-size multi-core suite.
The post-fix run completed with `SCRIPT_EXIT=0`; its output directory is
`results/tcc_merge_short.0gK2BW`. All six positive cases and the deliberate
negative control satisfied the script's assertions.

The SE syscall gate is a deliberate *irrevocable transaction* choice: it
holds commit permission through the external effect and final commit. The
paper also discusses a pseudo-overflow/transaction-boundary treatment of
system calls; this implementation is not a literal instruction-by-instruction
copy of that alternative. Full-system interrupts, MMIO and other untested semantic
cases remain outside this merge's demonstrated scope. The semantic checklist
is specification input, not a claim of formal equivalence to every paper
detail.

# TCC Ruby Commit-Path Verification — 2026-09-21

## Objective

Replace the previous direct functional-memory update at transaction commit with
an explicit Ruby protocol path, then verify atomic visibility, rollback, capacity
boundaries, and conflicting randomized executions.

## Implemented commit path

Each committing cache line now passes through three serialized phases while the
global commit token is held:

1. **Collect**: the sequencer builds a complete line from committed memory plus
   private speculative bytes and sends `TCC_COMMIT_DATA`. The directory stores
   it privately in state `C` and returns `TCC_COLLECT_ACK`.
2. **Publish/install**: `TCC_COMMIT` is sent to the directory and selected L1s.
   L1s observe conflicts/invalidate and acknowledge; the directory writes the
   complete line through Ruby memory, enters `A`, and returns
   `TCC_INSTALL_ACK`.
3. **Release**: after all publish and install acknowledgements, `TCC_RELEASE`
   changes the directory line from `A` to `I`, wakes stalled readers, and returns
   `TCC_RELEASE_ACK`. Only then does the sequencer complete the transaction and
   release the token.

The SE-mode backing-store bridge uses protocol data for immediate speculative
responses and for lines that have become protocol-authoritative. Untouched lines
still use the process loader's physical backing store.

## Deadlock repairs

- An L1 in `IL`, `II`, or `IW` now observes and acknowledges a remote Commit
  without dropping its outstanding miss. Treating Commit like an ordinary
  compatibility write previously formed the cycle
  `read waits release -> release waits publish ACK -> ACK waits IL -> IL waits data`.
- Directory Release uses `wakeUpAllBuffers(address)`, because a stalled Read and
  the Release message share the same rank-0 request input. `wakeUpBuffers` only
  wakes lower-ranked inputs and therefore could not wake that Read.

## Reproduction

Build:

```bash
env LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib:/usr/local/cuda/lib64 \
  scons --ignore-style build/X86_TCC/gem5.opt -j8
```

Directed suite:

```bash
env LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib:/usr/local/cuda/lib64 \
  REPETITIONS=1 RUN_TIMEOUT=90s \
  RESULT_ROOT="$PWD/results/tcc_commit_path_full_minimal_final_20260921" \
  util/tcc_experiments/run_tcc_minimal_semantics.sh
```

## Directed results

All 11/11 tests passed after diagnostic logging was removed.

| Test | Exit | PASS | simTicks | Commits | Aborts |
|---|---:|---:|---:|---:|---:|
| waw_war | 0 | 1 | 1,257,000 | 2 | 0 |
| multiwrite_restore | 0 | 1 | 6,228,000 | 2 | 1 |
| visibility | 0 | 1 | 10,988,500 | 1 | 0 |
| checkpoint_restore | 0 | 1 | 6,215,500 | 2 | 1 |
| buffered_multiwrite | 0 | 1 | 211,889,000 | 1 | 0 |
| atomic_snapshot | 0 | 1 | 114,698,000 | 192 | 55 |
| cross_dirty_line | 0 | 1 | 1,283,000 | 1 | 0 |
| compat_partial_write | 0 | 1 | 1,515,000 | 0 | 0 |
| capacity_write_127 | 0 | 1 | 52,997,000 | 4 | 0 |
| capacity_write_128 | 0 | 1 | 53,449,000 | 4 | 0 |
| capacity_write_129 | 0 | 1 | 54,506,500 | 4 | 0 |

`atomic_snapshot` completed 64 successful samples without a torn two-line
snapshot while exercising 55 real aborts.

## Randomized independent check

`util/tcc_verify/run_randomized_verification.sh` was run with 64 iterations per
core and seeds 1, 7, and 19. All 3/3 runs passed the program check, trace
projection, and independent trace checker. Each run committed 128 transactions;
abort counts were 30, 41, and 42 respectively.

## Claim boundary

This is strong bounded execution evidence, not a formal proof of all possible

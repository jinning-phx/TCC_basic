# TCC semantic merge record (2026-10-25)

Branch: `tcc-semantic-merge-20261024`. This integrates selected semantic
mechanisms from `origin/tcc-jinning-261024` into the gem5 25 TCC model.
It is not a wholesale replacement of the TCC protocol.

## Integrated behavior

- P-13 bounded write storage: a full local write buffer enters the
  token-protected write-through path, while original values remain available
  for rollback. The merged path retains network hold until publication or
  abort restoration completes.
- CPU-safe conflict restart: a doomed transaction keeps its private state
  while a stalled TimingSimpleCPU request drains; checkpoint restoration
  occurs only at the suspended CPU boundary. This prevents the old-path store
  from escaping as a nontransactional request.
- P-7 phase API: `m5_tm_begin_phase` starts an ordered transaction using
  the core's current phase. `m5_tm_phase_barrier` waits for all configured
  threads, then advances every participant's phase. The existing RubySystem
  ordered gate admits only the oldest active phase.
- The imported `stamp/` tree uses those phase entry and barrier operations.
  Its TCC build now derives gem5 include and m5 library paths from the
  checkout rather than a developer's home directory.

Existing opcodes 0x60 (restart) and 0x61 (I/O begin) were preserved. New
phase entry, phase barrier, and barrier initialization use 0x63, 0x64, and
0x65, respectively. Guest binaries built against the junior branch's
conflicting 0x60/0x61 assignment must be rebuilt.

## Reproduction

From the repository root, build gem5 and the local m5 library:

```sh
scons build/X86_TCC/gem5.opt -j8 --ignore-style
scons -C util/m5 build/x86/out/libm5.a -j8
LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib:${LD_LIBRARY_PATH} \
  bash tests/tcc_semantics/run_merge_short.sh results/my_merge_short
make -C stamp/kmeans -f ../common/Makefile.tcc -j4
```

The short suite includes a two-core phase API test. On this merge it passed
13 checks, including phase ordering, read/write overflow, remote network
hold, conflict rollback, and the former overflow/abort drain race.
`sem_phase_api` recorded 2 commits per core and 1 conflict abort per core;
the final log contained two phase-0 entries followed by two phase-1 entries.

A bounded two-core STAMP Kmeans run (`color100`, 4 clusters) exited 0
with 405 commits and 40 conflict aborts. It printed four finite centers,
but this imported benchmark has no explicit `TCC_ORACLE` marker, so that
run is an application smoke test rather than a proof of numerical
equivalence. The exact command and output are in
`results/merge_20261025_stamp_local_p2.log` (local, untracked).

The tests establish exercised paths and observed outputs, not exhaustive
state-space equivalence to the TCC papers. Longer STAMP matrices and
formalized phase/rollback invariants remain separate validation work.

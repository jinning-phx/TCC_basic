# Basic TCC conformance reproduction

This entry point reproduces the bounded conformance evidence for the Basic
global-token arbiter under the strict commit-boundary profile.  It does not
claim unbounded equivalence to the 2004 TCC papers.

## One command

```bash
cd /path/to/gem5_v25_tcc
util/tcc_verify/run_basic_conformance_repro.sh
```

The default command rebuilds `build/X86_TCC/gem5.opt`, then runs:

1. the independent checker/unit-test suite;
2. the Basic finite-state model;
3. the phased model in Basic mode only;
4. strict-boundary randomized traces for seeds 1, 7, and 19;
5. the 13 directed semantic microbenchmarks, including repeated-read opacity;
6. the protocol-transition directed suite;
7. strict-profile L1/Directory transition coverage and classification checks.

A timestamped directory is created below `results/`.  It contains the exact
commands, Git state, binary hash, configuration variables, logs, raw gem5
outputs, summaries, and SHA-256 checksums.

## Development run using an existing binary

```bash
BUILD=0 ITERATIONS=32 SEEDS='1' REPETITIONS=1 RUN_TIMEOUT=120s \
  RESULT_ROOT="$PWD/results/tcc_basic_repro_smoke" \
  util/tcc_verify/run_basic_conformance_repro.sh
```

## Full validation profile used by the report

```bash
BUILD=1 ITERATIONS=128 SEEDS='1 7 19' REPETITIONS=1 RUN_TIMEOUT=120s \
  RESULT_ROOT="$PWD/results/tcc_basic_conformance_report" \
  util/tcc_verify/run_basic_conformance_repro.sh
```

## Pass criteria

The command returns zero only when every step passes.  In particular:

- all unit and negative-control tests pass;
- both bounded Basic models terminate without invariant failure;
- every randomized row reports program, projection, trace, boundary, and
  configured-profile success;
- every directed microbenchmark reports `PASS`;
- the transition coverage tool reports no unexpected transition and no
  classification error.

Raw dynamic coverage is not expected to be 100 percent because the SLICC
machines contain defensive and redundant handlers.  Under the strict profile,
the current classified target is:

- L1Cache: 28 classified reachable transitions, all observed (28/63 raw), plus
  five classified redundant transitions and 30 retained defensive/unproven
  handlers;
- Directory: 21 classified reachable transitions, all observed (21/32 raw).

## Scope

Covered: explicit flat transactions, TimingSimpleCPU SE mode, independent Ruby
TCC, finite read/write sets, strict collect/publish/release completion, RAW
rollback, PC/general-register checkpoint recovery, and tested capacity edges.
The default configuration uses eager conflict restart so a transaction that has
read a line invalidated by a remote commit is restarted before it can continue
and observe a mixed-version snapshot. The deferred mode exists only as a
legacy diagnostic switch and is outside the correctness claim.

Not covered: nested transactions, complete exception/interrupt/I/O rollback,
DMA/device effects, arbitrary nontransactional observers, full-system mode, or
an unbounded refinement proof of all C++/SLICC executions.

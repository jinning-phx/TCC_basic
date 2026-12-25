# TCC_basic Validation

This document consolidates the final validation evidence for `TCC_basic`. The
correctness argument and implementation invariants are defined in
[`TCC_CONFORMANCE_SPEC.md`](TCC_CONFORMANCE_SPEC.md), and the system
implementation design in
[`TCC_IMPLEMENTATION_DESIGN.md`](TCC_IMPLEMENTATION_DESIGN.md).

## 1. Validation claim

Within gem5 SE mode, `TimingSimpleCPU`, Ruby, the declared TCC protocol
configuration, and the recorded workload and capacity contracts, the x86-64
and RISC-V RV64 implementations provide:

- private speculative writes that are invisible before commit;
- unique commit-token ownership and one transaction-level publication;
- read-version validation and rollback under conflicting commits or compatible
  writes;
- checkpoint restoration covering the declared ISA state;
- defined behavior for capacity overflow, ordered phases, syscall/I/O, and
  declared atomic operations;
- end-to-end correct results on the validated STAMP application matrix.

The evidence does not establish a formal refinement proof for all unbounded
C++/SLICC executions, general starvation freedom, RTL equivalence, complete
RVWMO fence semantics, or a general worst-case execution-time bound.

## 2. Evidence layers

| Layer | Purpose | Final evidence |
|---|---|---|
| Directed semantic tests | Trigger a specific transaction path or boundary | x86-64 directed suite; 19 RV64 scenarios on each protocol |
| Randomized transactional tests | Exercise interleavings, conflicts, rollback, and exactly-once transaction outcomes | Three x86-64 random seeds; deterministic RV64 randomized scenario |
| Abstract-model checks | Check bounded transition systems and invariant preservation | Python finite-state exhaustive checks for I-2, I-3, and I-4 under Basic and FIFO scheduling abstractions |
| Protocol assertions and counters | Confirm the claimed mechanism was actually exercised | Commit, conflict, overflow, doom, token-wait, AMO, and LR/SC counters |
| Application validation | Exercise complete program, syscall, and multi-core paths | Eight STAMP applications with application-specific result oracles |

Passing requires all of the following:

1. gem5 exits with status 0;
2. the console contains the expected `PASS` result or application oracle;
3. the console does not contain `fatal`, `panic`, `FAIL`, or an unexpected
   simulator exit;
4. the relevant transaction statistics confirm that the test exercised its
   target path;
5. multi-core application checks verify the application result rather than
   accepting simulator completion alone.

## 3. x86-64 validation

### 3.1 Semantic and protocol matrix

The x86-64 semantic set contains 22 source-level scenarios. The random
transaction scenario is additionally repeated with three deterministic salts:

| Area | Final result |
|---|---:|
| Directed transaction, rollback, ISA, overflow, I/O, and conflict scenarios | 21/21 PASS |
| Random transaction scenario, two cores, 3,000 transactions per seed | 3/3 seeds PASS |
| Distinct semantic scenarios | **22/22 PASS** |

The complete runner additionally builds the false-violation negative control
and executes three random salts, for 25 executed simulator runs in total.

The directed coverage includes:

- begin, commit, abort, explicit restart, and read-your-writes;
- WAR/WAW and transactional read/write conflict behavior;
- read-set and write-buffer overflow;
- ordered transactions and phase barriers;
- x86-64 general, `RFLAGS`, floating-point, x87, and segment-base checkpoint
  restoration;
- transactional locked RMW and private-write rollback;
- syscall/I/O permission and non-rollback behavior;
- mapped I/O, file-mapped stores and retries;
- foreign writes, partial and unaligned writes, false sharing, and repeated-read
  opacity.

Each random seed verifies that every logical transaction reaches exactly one
terminal outcome and that committed updates are not lost. Directed checks also
verify the relevant commit, conflict, overflow, commit-wait, and I/O counters.

### 3.2 STAMP application matrix

The bounded-input STAMP validation runs all eight applications on
`X86_TCC_OPT` at 2, 4, 8, and 16 x86-64 cores:

```text
8 applications x 4 core counts = 32/32 PASS
```

Every run requires at least one committed transaction, no simulator failure,
and an application-specific result check. Performance differences are not used
as correctness evidence.

The reproducible entry point is:

```bash
tests/tcc_stamp/x86/run_matrix.sh /tmp/tcc_x86_stamp_matrix
```

The runner also records the eight one-core reference runs separately from the
32 multi-core matrix rows.

## 4. RISC-V RV64 validation

### 4.1 Semantic matrix

The same 19 RV64 scenarios are run independently on the `TCC`, `TCC_OPT`, and
`TCC_ADAPT` builds:

```text
19 scenarios x 3 protocol builds = 57/57 PASS
```

| Area | Tests | Main checks |
|---|---|---|
| Transaction lifecycle | `riscv_tm_smoke`, `riscv_order_phase`, `riscv_phase_api` | begin, commit, abort, checkpoint, read-your-writes, ordering, phase barrier |
| Checkpoint state | `riscv_fp_checkpoint`, `riscv_vector_checkpoint` | integer, FP control state, integer PC, RVV register and vector-control restoration |
| Capacity and line boundaries | `riscv_read_overflow`, `riscv_write_overflow`, `riscv_partial_line` | read/write overflow, partial-line writes, unaligned writes, false sharing |
| Conflict and order | `riscv_conflict`, `riscv_foreign_write`, `riscv_waw_war`, `riscv_random_txn` | rollback, foreign-write doom, WAR/WAW, deterministic randomized transactions, commit serialization |
| syscall/I/O boundary | `riscv_io_begin`, `riscv_io_begin_mp` | permission before input and no rollback after the irreversible boundary |
| Transactional atomics | `riscv_atomics_in_txn`, `riscv_atomics_in_txn_mp`, `riscv_lrsc_in_txn_mp` | AMO old-value/private-overlay/rollback and two-core AMO and LR/SC conflict serialization |
| Compatibility atomics | `riscv_atomic`, `riscv_atomic_mp` | single- and two-core AMO and LR/SC behavior outside transactions |

The validation checks mechanism counters in addition to guest output. Recorded
values include:

- one read-set overflow and one write-buffer overflow;
- one foreign-write doom event;
- 199 conflict aborts each for the FP and RVV checkpoint tests;
- 11 issued AMOs in the single-core transactional AMO test;
- 255 issued attempts, including rollbacks, in the two-core AMO conflict test;
- 254 issued LR operations, including restarts, in the two-core LR/SC conflict
  test.

### 4.2 RISC-V STAMP matrix

All eight applications were cross-compiled as static RV64 binaries. The final
matrix covers all three protocol builds and core counts `{2, 4, 8, 16}`:

| Application | Verified result |
|---|---|
| Bayes | Exact score match against the one-core reference |
| Genome | Exact reconstructed gene sequence |
| Intruder | Detected attacks equal generated attacks |
| Kmeans | All cluster centers match the one-core reference within `1e-5` |
| Labyrinth | Application path verification passes |
| SSCA2 | Graph totals, prefix indexes, endpoint ranges, and deterministic adjacency checksum match |
| Vacation | Table invariants pass |
| Yada | Final mesh is valid and reports zero bad triangles |

The final rows are:

| Item | Count | Result |
|---|---:|---:|
| Multi-core application runs | 96 | 96/96 PASS |
| One-core application references | 8 | 8/8 completed |
| Total matrix rows | 104 | 0 failures |
| 16-core application/protocol points | 24 | Every point records commits from all 16 transaction sequencers |

Each result cell in the application matrix represents all three protocol
builds. A protocol change does not change the application oracle. The
one-core `TCC_OPT` runs provide references where an application needs exact
output comparison; other applications use their internal result-integrity
oracle.

## 5. Property-to-evidence summary

| Top-level property | Main implementation support | Primary validation evidence |
|---|---|---|
| C1 SWMR | I-1, I-2, I-4; unique token and phase gate | commit-wait and ordered-phase tests, token invariants, multi-core STAMP |
| C2 Data-Value | I-2, I-3, I-9; version revalidation, doom, compatible-write protection | random transactions, foreign-write, WAR/WAW, overflow, repeated-read tests |
| C3 Atomic commit | I-1, I-10; commit package and protected overflow | overflow tests, commit ACK accounting, application oracles |
| C4 Commit ordering | I-1, I-4; commit sequence and oldest-phase gate | phase tests, finite-state ordering invariant, multi-core STAMP |
| C5 Rollback invisibility | I-3, I-6-I-10; checkpoint, rollback, I/O gate, atomic overlay | checkpoint tests, transactional atomics, syscall/I/O tests, random final-state checks |

## 6. Reproduction

Model builds, validation build paths, and runnable commands are maintained in
[`README.md`](../../README.md). The main entry points are:

- `tests/tcc_semantics/run_merge_short.sh` for the x86-64 short semantic suite;
- `tests/tcc_semantics/run_x86_semantics.sh` for the complete x86-64 semantic
  matrix;
- `tests/tcc_stamp/x86/run_matrix.sh` for the bounded-input x86-64 STAMP
  matrix;
- `python3 -m unittest discover -s util/tcc_verify -p 'test_*.py' -v` for the
  abstract-model and trace-checker unit tests;
- `python3 util/tcc_verify/tcc_invariants_z3.py` for the bounded Z3 mechanism
  model and its token-removal negative control;
- `util/tcc_verify/run_basic_conformance_repro.sh` for the combined bounded
  conformance bundle;
- `util/tcc_verify/run_randomized_arbiter_matrix.sh` for randomized
  `TCC`/`TCC_OPT`/`TCC_ADAPT` trace projection;
- `tests/tcc_semantics/riscv/run_riscv_matrix.sh` for all built RV64 protocol
  variants;
- `tests/tcc_stamp/riscv/run_representative.sh` for Kmeans, Labyrinth, Intruder,
  and Yada;
- `tests/tcc_stamp/riscv/run_scaleout.sh` for Bayes, Genome, SSCA2, and
  Vacation.

The STAMP runners build their guest binaries by default. Output logs, console
files, `stats.txt`, and summaries should be directed to a user-selected output
directory outside version control.

The Python abstract model is a bounded exhaustive exploration; a separate
bounded Z3 model checks the abstract transition relation for I-2, I-3, and
I-4 and requires a token-removal variant to produce an I-2 counterexample.
Neither model proves arbitrary-size executions or refines the C++/SLICC
implementation. The Python phase model covers the Basic and FIFO scheduling
abstractions. TCC's safety invariants are scheduling-order independent, while
the concrete `TCC_ADAPT` implementation is exercised separately by the
semantic and randomized implementation matrices. The model does not prove
that the adaptive heuristic itself is starvation-free.

## 7. Conclusion boundary

The validated statement is:

> Within the declared SE, `TimingSimpleCPU`, Ruby/TCC, capacity, workload, and
> platform scope, the x86-64 and RISC-V RV64 implementations satisfy the
> defined TCC properties through the stated invariants, directed and randomized
> tests, abstract checks, and application oracles.

This statement does not generalize to arbitrary programs, inputs, core counts,
capacities, schedules, device effects, privileged execution, or future
modifications that have not been revalidated.

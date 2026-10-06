# TCC Requirement-to-Evidence Traceability

This table prevents a code feature from being reported as a verified property.
Line numbers are intentionally avoided because they drift; class and function
names are the stable anchors.

| ID | Requirement | Implementation anchor | Directed evidence | Current status | Missing evidence |
|---|---|---|---|---|---|
| INV-01 | Uncommitted writes remain private | `TCCSequencer::makeRequest`, `bufferStore`, `m_write_buffer` | `tcc_visibility.c`, `tcc_buffered_store_packet.c` | Directed PASS x3 2026-09-20 | overflow/replacement-path visibility tests |
| INV-02 | Read-own-write and partial-byte overlay | `loadFullyBuffered`, `overlayBufferedBytes`, `tccPostDataAccess` | `tcc_partial_line.c`, `tcc_successive_partial_line.c` | Directed tests exist | current reproducible PASS record |
| INV-03 | Repeated writes expose final bytes only | byte-keyed overwrite in `bufferStore` | `tcc_multiwrite_restore.c` | Directed test exists | explicit committed final-value assertion |
| INV-04 | Multi-line publication is atomic at the architectural commit point | collect/publish ACK barrier in `TCCSequencer::tmCommit`; `COMMIT_LINEARIZE` emitted before release injection | `tcc_atomic_snapshot.c`, `tcc_cross_dirty_line.c`; `model_check_tcc_phases.py`; concrete per-line phase/ACK projection | Bounded two-line proof plus Basic seeds 1/7 and Basic/FIFO/Timestamp seed 1 phase-trace PASS (2026-10-06) | larger core/line/seed domains |
| INV-05 | At most one publisher | `RubySystem::tccAcquireCommit`, `tccReleaseCommit`, `m_tcc_commit_owner` | `tcc_arbiter_contention.c`, `tcc_arbiter_pthread_v25.c` | Directed PASS 2026-09-19 | negative fault-injection test |
| INV-06 | Stale readers cannot commit | versions captured by `rememberReadVersion`; validation in `TCCSequencer::tmCommit`; remote path dooms conflicts | `tcc_pthread_conflict.c`, `tcc_commit_ready_conflict.c` | Directed tests and application aborts | explicit stale-commit negative test |
| INV-07 | Abort discards speculative state | `tmAbort`, `clearTransaction` | `tcc_multiwrite_restore.c`, overflow rollback tests | State cleanup assertion + directed PASS 2026-09-19 | unchanged-memory oracle and negative test |
| INV-08 | Retry restores architectural state | `tmAbort`, `tmRestart`, pseudo-instruction CPU integration | restart phase tests | TimingSimpleCPU directed PASS x3 2026-09-20 | O3, exception, and interrupt coverage |
| INV-09 | Successful history has a legal serial replay | monotonically ordered `COMMIT_LINEARIZE`; line versions | randomized transactional stress projected from gem5 `RubySequencer` logs and checked by `check_tcc_trace.py` | PASS for Basic seeds 1/7 and Basic/FIFO/Timestamp seed 1, 16 iterations/core (2026-10-06) | larger seeds/addresses/cores and a phase-aware two-line reference model |
| INV-10 | Exactly one terminal event per dynamic transaction | active-state guards in `tmCommit`/`tmAbort`; checker rejects abort after linearization or duplicate terminal events | randomized concrete trace projection/check | PASS for the same short randomized matrix (2026-10-06) | negative duplicate-terminal fault injection |
| CAP-01 | Capacity boundary is defined | `readWouldOverflow`, `writeWouldOverflow`, `acquireForOverflow` | capacity 127/128/129 and read-overflow tests | Directed tests exist | rerun and document exact policy |
| REP-01 | Replacement cannot lose speculative state | private write map is outside cache; read versions retained | no complete focused evidence | Partial | forced eviction during active transaction |
| ARB-B | Basic exclusive commit | `RubySystem::tccAcquireCommit` default branch | arbiter contention tests; short randomized trace | Implemented; semantic checker PASS | fairness is not claimed |
| ARB-F | FIFO queue order | fair branch of `tccAcquireCommit` | Basic/FIFO application matrix; short randomized trace | Functional and semantic checker PASS | same-cycle request order oracle and cancellation test |
| ARB-T | Oldest timestamp order | `tccAllocateTimestamp`, `tccTimestampCanCommit` | `tcc_timestamp_order.c`; short randomized trace | Directed and semantic checker PASS | formal blocker-state contract and bounded-policy work |
| TIME-01 | Total/max commit wait | `finishCommitWait` statistics | Kmeans 18-point matrix | Measured | mutually exclusive child-state accounting |
| TIME-02 | Timestamp head-of-line delay | `finishTimestampOrderWait` statistics | Kmeans high/16: max 3992 cycles | Measured | distinguish ready/non-ready blocker |
| EXC-01 | Interrupt/exception/syscall behavior | not fully specified | none sufficient | Unverified | define policy then test |
| NEST-01 | Nested transaction behavior | no conformance claim | none | Unsupported/unverified | reject explicitly or implement |
| APP-KM | STAMP Kmeans | STAMP patch and scripts | 18/18 exit status 0 | Reproduced | tolerance-based output oracle |
| APP-SS | STAMP SSCA2 | STAMP patch `ssca2/Makefile.tcc` | Basic 1/2-core smoke PASS | Initial integration | 4/8/16 and three-arbiter matrix, exact output oracle |

## Required evidence record

Every PASS promoted into this table must include:

- repository commit;
- exact command;
- binary/configuration;
- random seed where applicable;
- output directory;
- `stats.txt` and `config.ini/config.json`;
- expected and observed terminal state;
- final-memory/output oracle;
- assertion and checker status.

## Immediate closure order

1. COMPLETED 2026-09-19: online ownership, cleanup, and terminal-event assertions.
2. COMPLETED 2026-09-19: current-binary minimum directed suite.
3. COMPLETED 2026-09-20: dirty-read and TimingSimpleCPU register/PC oracles.
4. COMPLETED 2026-10-06: seven-event trace schema, including the exact release-barrier `COMMIT_LINEARIZE` point, plus unit-tested gem5 projection and offline serial-history checker.
5. COMPLETED 2026-10-06: short randomized semantic stress for Basic, FIFO, and Timestamp arbitration.
6. COMPLETED 2026-10-06: phase-aware two-line model exhaustively checks both line orders under Basic, FIFO, and Timestamp arbitration.
7. COMPLETED 2026-10-06: concrete collect/publish/release sends and all ACK types project into the phase contract and match Ruby statistics.
8. NEXT: close reachable-but-uncovered L1 transitions.
9. NEXT: close replacement/capacity and exception/interrupt policies, then expand random core/seed coverage.

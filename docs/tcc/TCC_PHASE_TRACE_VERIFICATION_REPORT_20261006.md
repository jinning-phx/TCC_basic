# TCC Concrete Phase-Trace Verification Report

Date: 2026-10-06  
Branch: `tcc-v25-migration`  
Implementation: `9c89cf9`

## 1. Objective

Connect the concrete gem5/Ruby collect, publish/install, linearize, and release
path to the executable phase contract. The previous checker observed transaction
loads, stores, boundaries, and the exact linearization point, but did not observe
each line-level request and acknowledgement.

## 2. Concrete events

The sequencer now emits these records for every written cache line:

- `COMMIT_COLLECT` before injecting commit data;
- `COMMIT_COLLECT_ACK` when the Directory confirms collection;
- `COMMIT_PUBLISH` before injecting publication, including the expected number
  of remote L1 recipients;
- `COMMIT_INSTALL_ACK` when the Directory confirms installation;
- one `COMMIT_PUBLISH_ACK` for every remote L1 acknowledgement;
- `COMMIT_LINEARIZE` after every install/publish ACK and before release;
- `COMMIT_RELEASE` before injecting line release;
- `COMMIT_RELEASE_ACK` when the Directory confirms release;
- `COMMIT_END` only after every release acknowledgement.

The SLICC-to-Sequencer ACK interface now carries both cache-line address and
commit order. This allows the checker to match acknowledgements to individual
lines rather than validating aggregate counts alone.

## 3. Executable checks

The checker rejects:

- duplicate phase sends or ACKs;
- ACK before its corresponding send;
- publish before all collect ACKs;
- publish of a line that was not collected;
- excess remote L1 publish ACKs;
- linearization before all collect, install, and remote-publish ACKs;
- a phase record whose commit order changes mid-transaction;
- abort after collection begins;
- release before linearization;
- `COMMIT_END` before all release ACKs.

The projector additionally compares trace counts with:

- `m_tcc_commit_data_messages`;
- `m_tcc_commit_data_acks`;
- `m_tcc_commit_install_acks`;
- `m_tcc_commit_publish_acks`;
- `m_tcc_commit_release_acks`;
- the existing begin, commit, and abort counters.

## 4. Verification

### Unit and bounded-model regression

```bash
cd util/tcc_verify
python3 -m unittest \
  test_project_gem5_tcc_trace.py \
  test_check_tcc_trace.py \
  test_model_check_tcc_phases.py
python3 model_check_basic_tcc.py
python3 model_check_tcc_phases.py
```

Result: **24/24 unit tests PASS**. The one-address model remains 52 states and
70 transitions. The phased model remains PASS for Basic (683 states), FIFO
(685 states), and Timestamp (397 states).

Both `build/X86_TCC/gem5.opt` and `build/X86_TCC_OPT/gem5.opt` rebuild and link.

### Basic concrete histories

```bash
ITERATIONS=16 SEEDS='1 7' \
RESULT_ROOT=/tmp/tcc_phase_trace_verify RUN_TIMEOUT=120s \
util/tcc_verify/run_randomized_verification.sh
```

| Seed | Program | Projection | Checker | Commits | Aborts | Projected events |
|---:|---|---|---|---:|---:|---:|
| 1 | PASS | PASS | PASS | 32 | 7 | 917 |
| 7 | PASS | PASS | PASS | 32 | 9 | 923 |

For each seed, 32 commits generated exactly:

- 96 collect sends and 96 collect ACKs;
- 96 publish sends and 96 install ACKs;
- 192 remote L1 publish ACKs;
- 32 linearization events;
- 96 release sends and 96 release ACKs;
- 32 commit-end events.

`stats_verified` is true for both histories.

### Arbitration regression

```bash
ITERATIONS=16 SEEDS='1' \
RESULT_ROOT=/tmp/tcc_phase_trace_arbiter RUN_TIMEOUT=120s \
util/tcc_verify/run_randomized_arbiter_matrix.sh
```

Basic, FIFO, and Timestamp each complete 32 commits with 7 aborts and 917
projected events. Program output, trace projection, phase checker, and statistics
cross-check all pass. This is semantic evidence, not a performance comparison.

## 5. Remaining boundary

The observed concrete commit path now refines the bounded phase contract for the
recorded executions. This still does not prove unobserved controller transitions,
arbitrary system sizes, exception/I/O behavior, or an unbounded C++/SLICC
refinement theorem. The next priority is closing the remaining L1 transition
coverage classifications.

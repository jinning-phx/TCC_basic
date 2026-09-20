# gem5 TCC concrete-to-abstract trace refinement — 2026-09-20

## Objective

Connect real gem5/Ruby executions to the independent TCC transaction oracle.
The previous pipeline stripped the debug prefix with `grep | sed`; that lost
simulation ticks and source-component identity and could not detect missing
terminal events. The new pipeline validates the concrete record, projects it to
the abstract six-event contract, cross-checks statistics, and then runs the
semantic checker.

## Implementation

- `util/tcc_verify/project_gem5_tcc_trace.py`
  - parses `tick: component: TCC_TRACE {json}`;
  - validates nondecreasing ticks and sequencer/core identity;
  - rejects malformed JSON, unknown events and invalid required fields;
  - preserves every BEGIN/COMMIT_START/COMMIT_END/ABORT event;
  - filters LOAD/STORE only to the declared shared-memory oracle range;
  - cross-checks begin/commit/abort counts with `stats.txt`;
  - writes a machine-readable projection summary.
- `util/tcc_verify/test_project_gem5_tcc_trace.py`
  - covers valid projection/range filtering and six negative conditions.
- Both randomized runners now report separate `projection_pass` and
  `trace_pass` columns and fail if either stage fails.

## Verification

Unit suite:

```bash
cd util/tcc_verify
python3 -m unittest test_project_gem5_tcc_trace.py test_check_tcc_trace.py
```

Result: 12/12 PASS.

Historical 2-core randomized arbiter matrix (`ITERATIONS=128`):

| run | projection | checker | concrete | projected | begins | commits | aborts |
|---|---:|---:|---:|---:|---:|---:|---:|
| basic seed 1 | 1 | 1 | 394953 | 993 | 331 | 256 | 75 |
| basic seed 19 | 1 | 1 | 419703 | 1023 | 341 | 256 | 85 |
| basic seed 73 | 1 | 1 | 419118 | 1038 | 346 | 256 | 90 |
| fifo seed 1 | 1 | 1 | 394953 | 993 | 331 | 256 | 75 |
| fifo seed 19 | 1 | 1 | 419703 | 1023 | 341 | 256 | 85 |
| fifo seed 73 | 1 | 1 | 419118 | 1038 | 346 | 256 | 90 |
| timestamp seed 1 | 1 | 1 | 411377 | 1017 | 339 | 256 | 83 |
| timestamp seed 19 | 1 | 1 | 429135 | 999 | 333 | 256 | 77 |
| timestamp seed 73 | 1 | 1 | 428253 | 1029 | 343 | 256 | 87 |

Aggregate: 9/9 projection PASS, 9/9 semantic checker PASS, 3,736,313 concrete
events, 9,153 projected events, 2,304 commits and 747 aborts. All transaction
counter triples equal their independent gem5 statistics.

Fresh reproducibility runs:

```bash
ITERATIONS=16 SEEDS='1' \
  RESULT_ROOT="$PWD/results/tcc_trace_projection_fresh" \
  util/tcc_verify/run_randomized_verification.sh

ITERATIONS=16 SEEDS='1' \
  RESULT_ROOT="$PWD/results/tcc_trace_projection_matrix_fresh" \
  util/tcc_verify/run_randomized_arbiter_matrix.sh
```

The first run passed 1/1. The matrix passed 3/3 for Basic, FIFO and Timestamp.
Each mode committed 32 transactions; observed aborts were 8, 8 and 7.

## Claim boundary and next step

These results show that every recorded execution in this bounded matrix refines
the implemented abstract transaction-history rules and that trace completeness
matches gem5 transaction counters. They do not establish a machine-checked proof
for unobserved C++/SLICC transitions, cache replacement, exceptions or arbitrary
multi-line commit interleavings.

The next highest-risk gap is the transaction commit-data path: committed bytes
are still installed functionally while Ruby transports commit control. The next
implementation task is a collect/publish/ack protocol that makes multi-line data
transfer and atomic visibility explicit before SystemC/RTL migration.

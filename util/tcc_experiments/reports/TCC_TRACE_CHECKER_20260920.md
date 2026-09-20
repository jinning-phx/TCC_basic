# TCC Trace Refinement Checker — 2026-09-20

The independent six-event semantic checker and the concrete gem5 trace
projector are in `util/tcc_verify`.

The semantic checker validates read-own-write, committed-value loads,
dirty/stale read rejection, RAW invalidation, abort isolation, legal
COMMIT_START/COMMIT_END order, terminal uniqueness and optional final memory.

The projector validates the concrete log before projection:

- every `TCC_TRACE` record has valid JSON and a known event;
- simulation ticks are nondecreasing;
- `l1_cntrlN.sequencer` agrees with payload `core=N`;
- transaction/core identifiers and event-specific fields are valid;
- BEGIN, COMMIT_END and ABORT totals agree with gem5 statistics;
- address filtering removes only irrelevant LOAD/STORE events, never boundaries.

Unit tests:

```text
............
Ran 12 tests in 0.001s
OK
```

Historical arbiter matrix: 9/9 projection PASS and 9/9 semantic checker PASS.
The logs contain 3,736,313 concrete transaction events and project to 9,153
abstract events. Every run contains 256 successful commits; aborts range from
75 to 90.

Fresh script tests with 16 iterations:

- Basic-only runner: 1/1 projection PASS and checker PASS;
- Basic/FIFO/Timestamp matrix: 3/3 projection PASS and checker PASS;
- each mode produced 32 successful commits; aborts were 8, 8 and 7.

This closes the previous emitter-to-checker integration gap and supplies bounded
observational refinement evidence. It does not prove unobserved implementation
paths or full C++/SLICC-to-paper equivalence.

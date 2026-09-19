# Minimal TCC Trace Checker — 2026-09-20

The offline checker and six-event format are in `util/tcc_verify`.

Checks implemented:

- read-own-write and committed-value loads;
- dirty/stale read rejection;
- RAW invalidation of active readers;
- stale transaction commit rejection;
- abort isolation;
- legal COMMIT_START/COMMIT_END sequencing;
- one terminal event per transaction identifier;
- final-memory comparison when an expected image is supplied.

Unit tests:

```text
....
Ran 4 tests in 0.001s
OK
```

Negative tests deliberately inject a dirty read, stale conflicting commit, and
COMMIT_END without COMMIT_START. All are detected.

This commit establishes the independently testable oracle and trace contract.
It does not yet claim end-to-end gem5 history validation because the optional
gem5 trace emitter is the next integration step.

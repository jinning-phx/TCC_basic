# TCC Bounded Phase-Model Report

Date: 2026-10-06  
Branch: `tcc-v25-migration`  
Predecessor evidence: `a5a6664`, `5f9849a`  
Phase-model implementation: `ac68149`

## 1. Verification question

Can a two-line TCC transaction preserve transaction-atomic visibility when
collect, publish, and release operations for the two lines interleave with
another core's loads, retry, and commit request? Does the answer remain the same
under Basic, FIFO, and oldest-timestamp commit selection?

## 2. Model boundary

`util/tcc_verify/model_check_tcc_phases.py` exhaustively explores:

- two cores;
- two independently accessed cache-line abstractions;
- one read-modify-write transaction per core;
- either read order for the two lines;
- either collect, publish, and release line order;
- explicit request, wait, validate, collect, publish, linearize, release, and
  commit-end steps;
- at most one RAW abort/retry per transaction;
- Basic, FIFO, and single-age oldest-timestamp arbitration.

The model separates `installed` data from architecturally `committed` data.
Publish may install one line before the other, but collected lines remain busy
and are not readable. Both versions and the committed snapshot advance together
at `LINEARIZE`. Release then makes the already committed lines readable one at a
time. A reader may temporarily collect values from different eras, but its
captured versions must fail validation and force retry.

## 3. Checked invariants

The exploration rejects any state in which:

1. two publishers own different lines;
2. a busy line does not belong to the unique commit owner;
3. line versions advance separately;
4. committed line values do not form one serial transaction snapshot;
5. a readable line exposes installed-but-not-committed data;
6. a transaction validates a mixed two-line snapshot;
7. FIFO contains duplicates, a non-waiter, or the current owner;
8. collect, publish, linearize, release, or end occurs out of phase;
9. a terminal execution retains busy lines, a token owner, or FIFO entries;
10. the final memory cannot be replayed as the two successful transactions.

The test suite also injects an illegal readable partial publication and requires
the invariant checker to reject it.

## 4. Reproduction

```bash
cd util/tcc_verify
python3 model_check_tcc_phases.py
python3 -m unittest test_model_check_tcc_phases.py
```

Results:

| Mode | Reachable states | Transitions | Terminal states | Maximum depth | Maximum aborts/transaction |
|---|---:|---:|---:|---:|---:|
| Basic | 683 | 1,144 | 8 | 36 | 1 |
| FIFO | 685 | 1,144 | 8 | 36 | 1 |
| Timestamp | 397 | 686 | 4 | 36 | 1 |

All three explorations and all three Python unit tests pass.

## 5. Meaning of the result

This is a bounded proof of the abstract phase contract for the declared domain.
It strengthens the evidence for multi-line atomic publication and demonstrates
that changing among the three modeled arbitration rules does not change the
checked safety invariants.

It is not a formal equivalence proof of every C++/SLICC execution. The model does
not yet include arbitrary core counts, arbitrary write-set sizes, cache
replacement, capacity overflow, exception/I/O effects, message loss, or every
Ruby controller transition. Concrete phase/ACK trace projection is still needed
to show that every observed gem5 run follows the abstract phase transitions.

## 6. Concrete refinement follow-up

Completed by `9c89cf9`: gem5 now emits collect, publish/install, and release
request/acknowledgement events per line. The projector/checker verifies their
counts and ordering against Ruby statistics and this phase contract. The next
closure task is every reachable-but-uncovered L1 state transition.

# TCC Conformance Specification

Status: project verification contract
Scope: gem5 v25 Ruby TCC implementation
Normative words: MUST, MUST NOT, SHOULD, MAY follow RFC-style meanings.

## 1. Purpose and claim boundary

This document defines what this project means by "conforms to basic TCC".
Conformance is semantic, not source-code or cycle-for-cycle identity with one
illustrative implementation in the TCC papers.

A commit-arbitration policy (Basic, FIFO, Timestamp, or a later bounded policy)
is a permitted refinement only if it preserves every mandatory invariant below.
Performance, fairness, and timing predictability are separate claims and require
separate evidence.

The following are not implied by basic functional conformance:

- a finite worst-case transaction response time;
- fairness or starvation freedom;
- cycle accuracy relative to an RTL implementation;
- support for nested transactions, arbitrary interrupts, I/O, or atomic/locked
  operations inside a transaction;
- equality with a conventional MESI/PMSI protocol.

## 2. Abstract machine

Global state:

- committed memory `M`;
- a total order of successful commits `CO`;
- at most one commit-publication owner `owner`.

Per logical core `i`:

- state `S_i in {Idle, Executing, CommitWait, Publishing, Aborting}`;
- read set `RS_i`, including the committed version observed for each line;
- byte-addressed speculative write map `WS_i`;
- transaction identifier/timestamp;
- architectural checkpoint and restart location;
- optional arbitration metadata.

Abstract events are `BEGIN`, `LOAD`, `STORE`, `COMMIT_REQUEST`,
`COMMIT_PUBLISH`, `COMMIT_END`, `ABORT`, and `RETRY`.

## 3. Mandatory functional invariants

### INV-01: private speculative writes

Until `COMMIT_PUBLISH`, a transaction's stores MUST NOT alter committed memory
or become readable by another core.

### INV-02: read-own-write

A transactional load MUST return the newest overlapping bytes from its own
write set and committed values for bytes not covered by that write set.

### INV-03: final-value coalescing

Multiple stores by one transaction to the same byte MUST expose only the last
program-order value when that transaction commits.

### INV-04: atomic transaction publication

No observer may commit based on a state containing only a strict subset of one
transaction's published write set. A multi-line transaction has one logical
serialization point even if its transport uses multiple messages.

### INV-05: single global commit serialization

Successful publications MUST admit one total order. At most one transaction may
own the global publication resource at a time.

### INV-06: stale-reader rejection

If committed transaction `Tj` writes a line whose version was read by active
transaction `Ti`, `Ti` MUST NOT subsequently commit using that stale read.
It may be marked doomed eagerly or rejected by version validation at commit.

### INV-07: abort isolation

An aborted transaction MUST NOT change committed memory. Its speculative read,
write, ownership, ordering, and waiting state MUST be removed.

### INV-08: restart correctness

After an abort, retry MUST begin at the defined transaction restart point with
the required architectural state restored. This includes PC and all
architectural registers promised by the CPU/checkpoint interface.

### INV-09: serial-history equivalence

Replaying successful transactions atomically in `CO` order from the initial
memory MUST produce the same committed-memory result and explain every
non-speculative value used by a committed transaction.

### INV-10: terminal uniqueness

One dynamic transaction instance MUST have no more than one terminal result:
commit or abort, never both and never the same result twice.

## 4. Conflict contract

| Local active access | Remote committed access | Mandatory result |
|---|---|---|
| R(A) | W(A) | local transaction cannot commit stale state; abort/doom |
| R/W(A) | W(A) | same as RAW because A is in the local read set |
| W(A), no prior read | W(A) | commit order determines the final value |
| W(A) | R(A) | no rollback required solely by this pair |
| R/W(A) | access to B | no conflict when cache lines are distinct |

Conflict granularity is the implementation's tracked line granularity. False
conflicts are permitted for a conservative implementation; missed conflicts
are not.

## 5. Permitted implementation refinements

The following may vary without changing functional TCC conformance:

- Basic, FIFO, round-robin, Timestamp, or bounded-bypass arbitration;
- centralized token versus an equivalent distributed owner protocol;
- write-buffer organization and read-set representation;
- eager conflict notification versus lazy commit-time validation;
- commit-packet encoding, segmentation, and network topology;
- cache capacity, associativity, and line size;
- deterministic backoff and selective broadcast.

Each refinement must still satisfy INV-01 through INV-10. Fairness and bounded
latency must be stated and tested separately.

## 6. Arbitration-specific obligations

### Basic

Basic must preserve exclusive publication. Unless its selection and wake-up
rules provide fairness, no finite starvation-free WCL is claimed.

### FIFO

FIFO must enqueue each outstanding requester at most once, grant only the queue
head, remove canceled requests, and eventually wake the next eligible head.
Under the stated assumptions, its bound may be checked against

```
WCL <= (N - 1) * (H + P) + H
```

where each core has at most one outstanding request, `H` bounds publication
ownership, and `P` bounds the gap between services.

### Timestamp

Timestamp must define timestamp allocation, tie-breaking, retry behavior, and
which states block younger transactions. If an older non-ready transaction can
block a ready younger transaction, no readiness-independent finite WCL is
claimed. Timestamp order is a scheduling property, not a basic TCC correctness
requirement.

## 7. Capacity, replacement, and exceptional behavior

Every finite resource must define behavior at below-capacity, exactly-capacity,
and overflow points. Legal choices include abort or serialized overflow
handling, but speculative data must never leak.

Cache replacement must not silently lose the only speculative copy or its
conflict metadata.

Current project restrictions that require explicit validation or documentation:

- locked/atomic operations inside a basic TCC transaction are rejected;
- nested transactions are not claimed;
- interrupt, exception, syscall, and I/O semantics are not yet claimed as fully
  conformant;
- register/PC checkpoint restoration requires CPU-side evidence in addition to
  Ruby-side cleanup.

## 8. Timing decomposition

Functional conformance and predictability are distinct. Commit delay should be
measured with mutually exclusive residence states:

```
L_commit =
    L_arbiter +
    L_timestamp +
    L_publish +
    L_network +
    L_remote_check +
    L_completion
```

For each component record count, total cycles, and maximum cycles. Validate that
the decomposition equals total commit delay within an explicitly documented
measurement tolerance.

## 9. Verification obligations

TCC conformance requires converging evidence:

1. online invariants and legal-state assertions;
2. directed microbenchmarks covering every mandatory state/transition;
3. an independent, small transaction-history checker;
4. randomized transactional stress with reproducible seeds;
5. application completion plus reference-output validation;
6. timing-bound tests for any predictability claim;
7. negative/fault-injection tests demonstrating that the checkers detect
   dirty reads, partial publication, missed aborts, and stale commits.

Passing applications alone is insufficient. Source code alone is also
insufficient.

## 10. Evidence status

Status meanings:

- **Implemented**: code path is present and connected.
- **Directed PASS**: a focused current test has passed.
- **Historical result**: result files/reports exist but were not rerun for this
  document.
- **Partial**: some paths or assertions exist; full obligation is unmet.
- **Unverified**: no sufficient current evidence.

The authoritative status table is
[`TCC_TRACEABILITY.md`](TCC_TRACEABILITY.md). A row may only be upgraded when
its command, output path, and expected result are recorded.

## 11. Normative source basis

The semantic contract is distilled from the project's TCC paper set:

- Hammond et al., *Transactional Memory Coherence and Consistency*, ISCA 2004;
- Hammond et al., *Programming with Transactional Coherence and Consistency*,
  ASPLOS 2004;
- Hammond et al., *Transactional Coherence and Consistency: Simplifying
  Parallel Hardware and Software*, IEEE Micro 2004.

The verification methodology follows the layered pattern used by Hassan et al.,
*Predictable Cache Coherence for Multi-Core Real-Time Systems* (2017):
protocol-focused random stress, crafted transition/state microbenchmarks,
application completion/output checks, and validation of observed latency against
the stated bound. This project adds transaction-history checking because TCC
correctness is defined over transaction-level serialization and rollback.

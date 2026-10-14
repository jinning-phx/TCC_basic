# TCC Conformance Specification

Implementation baseline audited through `42553bf` (`tcc-v25-migration`). Exact
release-barrier linearization trace and executable checks: `a5a6664`.
Bounded two-line phased refinement model: `ac68149`.
Concrete per-line phase/ACK trace refinement: `9c89cf9`.

Status: project verification contract. Normative words MUST, MUST NOT, SHOULD,
and MAY follow RFC-style meanings.

## 1. Claim and scope

The implementation claim is semantic refinement, not cycle-for-cycle identity
with the authors' unpublished simulator or a unique hardware implementation.
The TCC papers specify observable transaction semantics and explicitly leave
several hardware choices open.

Within the supported scope, the current model claims:

> Explicit transactions executed by `TimingSimpleCPU` in gem5 SE mode use
> private speculative writes, a unique global publication order, remote
> read-after-write conflict detection, rollback, and retry. Every successful
> execution must be explainable by a legal transaction commit order.

Supported proof scope:

- explicit flat transactions delimited by gem5 TCC pseudo-instructions;
- `TimingSimpleCPU`, syscall-emulation mode, CPU memory accesses;
- the independent Ruby `TCC`/`TCC_OPT` protocols;
- Basic, FIFO, and single-age-timestamp commit selection;
- completed ordinary CPU nontransactional stores interleaved with transactions;
- finite read/write-set serialization policy used by this implementation.

Excluded from the conformance claim:

- nested transactions;
- transaction-contained locked/atomic accesses;
- rollback of exceptions, interrupts, syscalls, I/O, DMA, or device effects;
- privileged or unlisted `MiscRegClass` state and Full-System execution;
- non-CPU observers and nontransactional operation classes other than completed
  ordinary CPU stores;
- a machine-checked unbounded refinement proof for the C++ and SLICC source;
- a formal finite worst-case latency bound.

## 2. Primary sources and locator convention

`PDF p.N` is the one-based page in the archived PDF, so the evidence can be
located even when publisher page numbering is absent from a scan.

1. L. Hammond et al., "Transactional Memory Coherence and Consistency," in
   *Proceedings of the 31st Annual International Symposium on Computer
   Architecture (ISCA)*, 2004. Cited below as **ISCA'04**.
2. L. Hammond et al., "Programming with Transactional Coherence and
   Consistency (TCC)," in *Proceedings of the 11th International Conference on
   Architectural Support for Programming Languages and Operating Systems
   (ASPLOS XI)*, 2004. Cited below as **ASPLOS'04**.
3. L. Hammond et al., "Transactional Coherence and Consistency: Simplifying
   Parallel Hardware and Software," *IEEE Micro*, vol. 24, no. 6, 2004. Cited
   below as **MICRO'04**.

The ISCA paper defines the hardware model. The ASPLOS paper defines the
programming interface and ordered/partially ordered/unordered transactions.
The MICRO article is corroborating exposition, not a separate normative model.

## 3. Abstract machine and refinement boundary

Global abstract state:

- committed memory `M`;
- a total order `CO` of successful transaction publications;
- at most one publication owner `owner`.

Per-core abstract state:

- `Idle`, `Executing`, `CommitWait`, `Collecting`, `Installing`, `Releasing`,
  or `Aborting`;
- read set and observed committed version for each tracked line;
- private byte-addressed write set;
- transaction identity/age and optional scheduling metadata;
- checkpoint and restart location.

The required abstract events are `BEGIN`, `LOAD`, `STORE`, `COMMIT_REQUEST`,
`COLLECT`, `PUBLISH`, `COMMIT_LINEARIZE`, `COMMIT_END`, `ABORT`, and `RETRY`.
Transport ACKs refine the three commit phases but do not independently modify
the abstract commit order. The concrete trace emits `COMMIT_LINEARIZE` exactly
when the release barrier opens; Section 7.5 defines that refinement point.

## 4. Mandatory observable semantics

| ID | Semantic obligation | Paper evidence | Current refinement anchor |
|---|---|---|---|
| SEM-01 | Program execution is divided into transactions that execute speculatively and complete as atomic units. | ISCA'04 Sec. 2, PDF pp. 2-3; ASPLOS'04 Sec. 2, PDF p. 2. | `TCCSequencer::tmBegin`, `TCCSequencer::tmCommit`, and the pseudo-instruction CPU callbacks. |
| SEM-02 | Transaction stores remain local/private until commit. | ISCA'04 Sec. 2 and abstract, PDF pp. 1-2; ASPLOS'04 abstract and Sec. 2, PDF pp. 1-2. | Byte-addressed `m_write_buffer`, `m_write_lines`, and transactional store completion without an ordinary shared write. |
| SEM-03 | Commit permission is arbitrated system-wide; only the permitted transaction publishes. | ISCA'04 Sec. 2 and Sec. 2.2, PDF pp. 2 and 4; ASPLOS'04 Sec. 2, PDF p. 2. | `RubySystem::tccAcquireCommit`, `m_tcc_commit_owner`, and `tccReleaseCommit`. |
| SEM-04 | All final writes of one transaction become visible with one atomic transaction-level effect. | ISCA'04 abstract and Sec. 2, PDF pp. 1-2; ASPLOS'04 Sec. 2, PDF p. 2. | Token-held `collect -> publish/install -> release` protocol; Directory states `C/P/A` keep data busy/private until atomic release. |
| SEM-05 | Successful commits define the global memory order at transaction granularity. A transaction that commits earlier appears before the memory references of a transaction that commits later. | ISCA'04 "Consistency," Sec. 2, PDF p. 2; ASPLOS'04 "Consistency," Sec. 2, PDF p. 2. | Monotonic commit sequence in `RubySystem`; `m_commit_data_order` labels every line and acknowledgement of one commit. |
| SEM-06 | A transaction that read data subsequently written by an earlier committer must not commit with the stale read; it rolls back/restarts. | ISCA'04 Sec. 2, PDF pp. 2-3; ASPLOS'04 Sec. 2, PDF pp. 2-3. | `rememberReadVersion`, commit-time version validation, remote commit/read-set intersection, doomed transaction abort, and restart callback. |
| SEM-07 | Rollback discards speculative writes and restores enough processor state to re-execute the transaction. | ISCA'04 Sec. 2.2, PDF p. 4; MICRO'04 hardware overview, PDF pp. 2-3. | `TCCSequencer::tmAbort`, transaction cleanup, and `TmRegisterCheckpoint` restoration of PC, ordinary register classes, RFLAGS, and the explicit 12-entry user-visible x86 Misc whitelist. |
| SEM-08 | A commit informs other processors of the complete write set so that they can maintain coherence and detect stale reads. | ISCA'04 Sec. 2, PDF pp. 2-3; ASPLOS'04 Sec. 2, PDF pp. 2-3. | `TCC_COMMIT_DATA`, `TCC_COMMIT`, L1 publish acknowledgement, line invalidation, and conflict observation. |
| SEM-09 | WAW order follows commit order; WAR does not require rollback of the earlier reader merely because a later transaction writes the line. | ISCA'04 Sec. 2, PDF p. 3; ASPLOS'04 Sec. 2, PDF p. 3. | Unique publication order plus read-version validation; later published data overwrites earlier committed bytes. |
| SEM-10 | Finite speculative state must have a correct overflow policy even when performance degrades. | ISCA'04 Secs. 2.2 and 4.2, PDF pp. 4 and 6; ASPLOS'04 Sec. 3, PDF p. 3. | `readWouldOverflow`, `writeWouldOverflow`, token acquisition, and serialized overflow execution. |

### 4.1 Project invariant identifiers

The existing traceability and test reports use the following stable invariant
IDs. They are concrete verification obligations derived from SEM-01--SEM-10.

| ID | Required invariant |
|---|---|
| INV-01 | Until publication, speculative stores MUST NOT alter committed memory or become readable by another core. |
| INV-02 | A transactional load MUST overlay the newest bytes from its own write set on the committed baseline. |
| INV-03 | Repeated stores to one byte MUST expose only the last program-order value. |
| INV-04 | No successful observer may use a state containing only a strict subset of one transaction's published write set. |
| INV-05 | At most one transaction owns publication; successful publications form one total order. |
| INV-06 | A transaction with a stale read MUST NOT commit using that value. |
| INV-07 | Abort MUST leave committed memory unchanged and remove private transaction state. |
| INV-08 | Retry MUST resume at the defined restart point with every checkpointed architectural value restored. |
| INV-09 | Successful transactions and their reads MUST admit an atomic replay in commit order. |
| INV-10 | One dynamic transaction MUST have exactly one terminal result: commit or abort. |

## 5. Conflict contract

| Local active access | Earlier remote committed access | Mandatory result |
|---|---|---|
| `R(A)` | `W(A)` | Local transaction MUST NOT commit stale state; abort/doom. |
| `R/W(A)` | `W(A)` | Same as RAW because `A` is in the local read set. |
| `W(A)` with no prior read | `W(A)` | Commit order determines the final value; no rollback solely for WAW. |
| `W(A)` | `R(A)` | No rollback required solely for WAR. |
| `R(A)` | ordinary nontransactional `W(A)` | Local transaction MUST NOT commit stale state; abort/doom. |
| Access to `A` | Access to distinct line `B` | No conflict is required. |

The implementation may conservatively detect false conflicts at its tracking
granularity. It MUST NOT miss a true conflict within that granularity.

## 6. Paper-permitted implementation choices

These choices are not part of Basic-TCC semantic equivalence. They may affect
performance, fairness, and predictability, but a choice is conforming if it
preserves every obligation in Section 4.

| CHOICE ID | Paper-permitted choice | Paper evidence | Project choice |
|---|---|---|---|
| CH-01 | Centralized arbiter or distributed commit-permission algorithm. | ISCA'04 Sec. 2.2, PDF p. 4. | Central state in `RubySystem`. |
| CH-02 | Arbitration tie-break/order, provided publication remains exclusive and program-required order is respected. | ISCA'04 Secs. 2 and 2.1, PDF pp. 2-3; ASPLOS'04 Secs. 2-3, PDF pp. 2-4. | Basic arrival/event order, FIFO queue, or oldest age timestamp. |
| CH-03 | Broadcast bus or network and an unordered fabric, provided stores from different commits are not reordered or overlapped. | ISCA'04 Sec. 2, PDF p. 2 and Fig. 1. | Ruby message buffers/network plus a global token across all phases. |
| CH-04 | Address-only commit invalidation or address+data update. | ISCA'04 Sec. 2, PDF p. 3; MICRO'04 hardware overview, PDF pp. 2-3. | Full-line collection at Directory, publication/invalidation at L1, installation through Ruby memory. |
| CH-05 | One read bit per line or finer word/byte read tracking. | ISCA'04 Sec. 2.2, PDF p. 4. | Read versions tracked at cache-line granularity. |
| CH-06 | Modified state inside cache or in a separate write/address buffer. | ISCA'04 Sec. 2.2, PDF pp. 4-5. | Separate byte-addressed private write buffer outside Ruby cache-line replacement. |
| CH-07 | Hardware shadow-register checkpoint or a software-assisted checkpoint. | ISCA'04 Sec. 2.2, PDF p. 4. | gem5 CPU callback saves PC and supported architectural register classes. |
| CH-08 | Ordered, partially ordered, or unordered transaction commit constraints. | ISCA'04 Sec. 2.1, PDF pp. 3-4; ASPLOS'04 Sec. 3, PDF pp. 3-5. | Flat transactions by default; limited ordered interface exists. General phase/sequence graphs are not claimed. |
| CH-09 | Overflow may split at legal boundaries or serialize while holding commit permission through an indivisible region. | ISCA'04 Sec. 4.2, PDF p. 6; ASPLOS'04 Sec. 3, PDF p. 3. | Serialize on capacity overflow; do not silently split the explicit transaction. |

### 6.1 Arbitration-specific obligations

Basic, FIFO, and Timestamp are legal scheduling refinements only if they
preserve all mandatory safety obligations.

- **Basic** MUST preserve exclusive publication. No fairness or finite
  starvation-free WCL is claimed from safety alone.
- **FIFO** MUST enqueue a requester at most once, grant only the queue head,
  remove canceled requests, and wake the next eligible head. Under the explicit
  assumptions that every core has at most one outstanding request, publication
  ownership is bounded by `H`, and inter-service delay is bounded by `P`, its
  candidate bound is `WCL <= (N - 1) * (H + P) + H`.
- **Timestamp** MUST define allocation, ties, retry age, and which older states
  block a younger ready transaction. If a non-ready older transaction can block
  indefinitely, no readiness-independent finite WCL follows.

These are timing/scheduling obligations, not alternative definitions of TCC
transaction correctness.

### 6.2 Capacity, replacement, and exceptional behavior

Below-capacity, exactly-capacity, and overflow behavior MUST be defined for
every finite resource. Replacement MUST NOT discard the only speculative value
or conflict metadata. The project's private write map is outside cache
replacement; read versions remain in sequencer state. The current overflow
policy serializes rather than silently splitting an explicit transaction.

Locked/atomic operations inside a transaction are rejected. Nested
transactions and rollback of interrupt, exception, syscall, I/O, DMA, device,
or privileged/unlisted `MiscRegClass` effects are outside the current claim and
MUST NOT be implied by passing user-mode tests.  The checkpoint does include
RFLAGS plus the explicit user-visible whitelist `X87Top`, `Fcw`, `Fsw`, `Ftw`,
`Mxcsr`, `Fiseg`, `Fioff`, `Foseg`, `Fooff`, `Fop`, `FsBase`, and `GsBase`.

Dynamic evidence is intentionally reported per field.  The
`tcc_sem_fp_checkpoint` conflict test directly observes MXCSR, FCW, and RFLAGS.
The `tcc_x87_env_checkpoint` conflict test uses FLDENV to load explicit poison
values and first asserts that x87 TOP, non-TOP FSW status, FTW, FOP, FIP,
FISEG, FDP, and FOSEG all changed in the architectural FXSAVE image.  It then
checks that every retry restores the exact transaction-start image.  The
`tcc_segment_base_checkpoint` test uses `arch_prctl` only as a register-poison
injection mechanism, proves activation through real `%fs:0` and `%gs:0` loads,
and checks that retry restores both effective bases.  This is evidence for
checkpointed register restoration; it does not extend the conformance claim to
general transaction-contained syscall side effects.

## 7. Concrete transaction refinement

### 7.1 Begin and execute

`tmBegin` creates the private transaction state and CPU checkpoint. Loads read
committed Ruby state with byte overlays from the local write buffer. Stores only
update the private byte map and written-line set. Therefore a transactional
store has no shared-memory linearization point.

### 7.2 Commit admission and validation

`tmCommit` marks the transaction commit-ready and requests the unique global
token. Basic, FIFO, and Timestamp select among requesters differently, but only
the selected owner can continue. The owner validates captured read versions
before any commit data enters the collection phase. Validation failure aborts
and releases the token.

### 7.3 Collect

For each written line the owner constructs the final complete line from the
committed baseline plus speculative byte overlays and sends `TCC_COMMIT_DATA`.
The Directory stores it in private state `C` and returns a collect ACK. Reads,
writes, and competing commit-data requests to the busy line stall. Collection
is not a visibility point.

### 7.4 Publish/install

After every collect ACK, the owner sends `TCC_COMMIT`. L1 controllers observe
the written line, invalidate committed copies, check active read sets, and ACK.
The Directory installs the collected line through Ruby memory and enters state
`A`. Requests to `A` remain stalled. The token remains owned across every line,
so two transaction publications cannot overlap.

### 7.5 Release and linearization

Only after all L1 publish ACKs and all Directory install ACKs does the owner
open the release barrier and send `TCC_RELEASE` for every line. Release changes
each Directory line from the installed-but-busy state to the ordinary state and
wakes stalled requests. The transaction completes and the token is released
only after all release ACKs.

The abstract linearization point is **opening the release barrier**:
all new line values are installed and all affected L1s have acknowledged the
publication before any blocked request can return a new value. Individual
release messages may arrive at different ticks, but a not-yet-released line
remains busy rather than returning an old value. `COMMIT_END` occurs later and
is a completion marker, not the visibility point. `TCCSequencer` now emits a
monotonically ordered `COMMIT_LINEARIZE` record immediately before injecting
the release messages. The projector preserves this event, and the independent
checker updates abstract committed memory at this event rather than at
`COMMIT_END`. The individual data messages are concrete refinement steps, not
independent abstract commits.

### 7.6 Conflict and rollback

In the default correctness profile, an active non-owner transaction whose read
set intersects a published remote write set is marked for restart and is
stopped/restarted before it can execute another guest-visible memory access.
The repeated-read opacity microbenchmark verifies that the transaction cannot
observe one value before the remote commit and the new value afterwards in the
same attempt. Deferred restart remains available only as a legacy diagnostic
mode and is outside this conformance claim. Once an owner begins private
collection, the implementation forbids aborting that owner.
This is safe only under the invariant that validation precedes collection and
no second committer can publish while the owner holds the token.

### 7.7 Ordinary nontransactional stores

A successful ordinary CPU store outside a transaction updates the Ruby
DataBlock and then bumps the committed line version.  That completion callback
is its trace linearization point.  An active transaction that previously read
the line fails version validation and must abort before it can linearize.  The
concrete trace records virtual `addr` for the ELF/initial-memory oracle and
physical `paddr` for Ruby coherence auditing.  This limited project extension
does not imply transactional rollback of syscalls, DMA, devices, or I/O.

## 8. Proof obligations and current evidence

Status meanings:

- **Enforced**: executable assertion/state guard exists in current code.
- **Bounded evidence**: directed/random executions exercise the property.
- **Bounded proof**: exhaustive abstract finite-state exploration exists.
- **Open**: the stated proof obligation is not closed.

| PO | Property | Enforcement/evidence | Status |
|---|---|---|---|
| PO-01 | Private writes do not modify committed state before publication. | Separate write buffer; visibility and buffered-store tests. | Enforced + bounded evidence. |
| PO-02 | At most one global publisher exists. | Global owner assertion and contention tests. | Enforced + bounded evidence. |
| PO-03 | Commit phases occur only in `collect -> publish -> release` order. | SLICC/Sequencer guards plus per-line `COMMIT_COLLECT`, `COMMIT_PUBLISH`, `COMMIT_RELEASE`, and ACK trace checking. | Enforced + concrete bounded evidence. |
| PO-04 | A stale reader cannot reach `COMMIT_END`. | Version validation, remote doom path, ordinary nontransactional-store trace, and abstract trace checker. | Enforced + bounded evidence. |
| PO-05 | Abort leaks no speculative bytes and produces exactly one terminal event. | Cleanup/terminal assertions and rollback tests. | Enforced + bounded evidence. |
| PO-06 | Multi-line publication has one abstract effect for transactional observers. | `atomic_snapshot`, token-held phase barriers, exact release-barrier `COMMIT_LINEARIZE`, `model_check_tcc_phases.py`, and concrete per-line phase/ACK histories. | Bounded proof for two cores/two lines plus concrete bounded evidence; arbitrary-size proof remains open. |
| PO-07 | Every emitted concrete execution projects to a legal abstract serial history. | gem5 trace projector plus independent history checker; virtual/physical address audit; five-seed randomized matrix. | Bounded evidence using the exact release-barrier and completed ordinary-store linearization points. |
| PO-08 | Basic two-core single-address conflicts preserve invariants and terminate. | `model_check_basic_tcc.py`: 52 states, 70 transitions, 4 terminal states. | Bounded proof for that finite domain only. |
| PO-09 | Finite capacity boundary preserves semantics. | 127/128/129-line directed tests and serialized overflow policy. | Bounded evidence. |
| PO-10 | Checkpoint restores every architecturally relevant effect in the stated user-mode whitelist. | PC/general-register tests plus poison/activation/restore tests for RFLAGS and all 12 explicit x86 Misc fields. | Bounded evidence for the 13-field user-visible whitelist; privileged/unlisted Misc state, exceptions, I/O, and other CPU models remain open. |
| PO-11 | Every reachable C++/SLICC transition refines an allowed abstract step. | Under the strict commit-boundary profile, all classified reachable transitions are observed: L1 28/28 (28/63 raw transitions) and Directory 21/21 (21/32 raw transitions); collect/publish/release sends and ACKs project into the phase contract. | Bounded evidence for the classified strict-profile state space; defensive/unproven transitions and other profiles remain open. |
| PO-12 | FIFO/Timestamp preserve safety independently of their scheduling order. | Random trace matrix plus the Basic/FIFO/Timestamp variants in `model_check_tcc_phases.py`. | Bounded proof for the declared two-core/two-line domain. |
| PO-13 | A remotely invalidated reader cannot continue and observe mixed committed versions in one attempt. | Eager conflict restart is the default; `tcc_repeat_read_conflict` forces a read/remote-commit/reread schedule and requires one restart plus the post-restart snapshot. | Enforced for the stated TimingSimpleCPU path + bounded evidence. |
| PO-14 | Restarting a thread already suspended at the strict commit boundary cannot leave a stale suspend request. | `scheduleTmConflictRestart` recognizes an already suspended context; strict randomized seed 29 exercises abort-from-wait and completes. | Enforced for TimingSimpleCPU + bounded regression evidence. |

## 9. Timing decomposition

Functional conformance and predictability are distinct. The measured commit
delay is decomposed into mutually interpretable residence costs:

```
L_commit =
    L_admission_and_arbiter +
    L_mode_ordering +
    L_modeled_packet_transfer +
    L_collect +
    L_publish_install +
    L_release
```

Current statistics include total and maximum commit wait, fixed-bin per-core
wait distributions, timestamp HOL wait, collect wait, publish/install wait,
release wait, packet bytes, retries, and network-wait events. Counts and cycles
must not be added unless their intervals are verified mutually exclusive.
Observed P95/P99/P99.9 and maxima are finite-trace results, not formal WCL.

## 10. Verification methodology

Conformance requires converging evidence:

1. source-level traceability from every paper obligation to stable functions,
   protocol actions, and states;
2. online assertions for ownership, phase ordering, cleanup, and terminal-event
   uniqueness;
3. directed microbenchmarks covering allowed and forbidden outcomes;
4. an independent finite abstract model and negative checker tests;
5. concrete gem5 trace projection into the abstract event contract;
6. randomized, reproducibly seeded transactional histories;
7. transition coverage plus reachability classification;
8. application completion and output oracles;
9. separate timing-bound tests for every predictability claim.

Passing applications alone is insufficient. Source inspection alone is also
insufficient. A dynamic test proves only the observed executions; a bounded
model check proves only its declared finite domain.

## 11. What can and cannot be claimed now

Defensible current statement:

> Within the stated SE/TimingSimpleCPU scope, the current gem5 model has code
> paths for the mandatory Basic-TCC safety semantics and the observed executions
> conform to the executable semantic contract. The evidence consists of code
> guards, directed tests, a finite one-address abstract model, exact
> release-barrier concrete-to-abstract trace checking, and real applications.

Not yet defensible:

- all C++/SLICC executions have been machine-proved equivalent to the paper;
- every Ruby transition has been observed or proved unreachable;
- multi-line collect/publish/release is proved for arbitrary cores, lines, and
  transactions rather than only the declared finite two-core/two-line domain;
- interrupts, exceptions, syscalls, I/O, DMA, nesting, and every CPU model obey
  the same rollback contract;
- any current observed maximum is a formal WCL bound.

## 12. Closure plan before further performance claims

1. **Completed:** emit an explicit release-barrier/linearization event, consume
   it in the concrete trace projector/checker, and cross-check terminal counts
   against gem5 statistics.
2. **Completed:** extend the abstract model from one address to two lines and
   explicit collect/publish/release states, including both per-line access and
   message orders.
3. **Completed:** parameterize the phase-aware model with Basic, FIFO, and
   oldest-timestamp arbitration; all preserve the checked safety invariants in
   the bounded domain.
4. **Completed:** extend the concrete trace with per-line collect,
   publish/install, and release send/ACK events; cross-check every aggregate
   event count against gem5 statistics.
5. **Completed for the strict classified target:** all 28 L1 and 21 Directory
   transitions classified reachable have been observed; retained defensive
   handlers remain explicitly outside the reachability proof.
6. **Completed for the Basic conformance bundle:** directed semantics,
   randomized histories, and transition coverage pass in one command.
7. **Completed for the explicit x86 checkpoint whitelist:** all 13 listed
   user-visible Misc fields have poison/activation/rollback evidence.
8. **Completed for ordinary CPU stores:** `NON_TX_STORE` is emitted only after
   successful Ruby completion, and mixed histories pass the independent final
   memory oracle with virtual and physical addresses retained.
9. Freeze the STAMP output-oracle matrix at one repository commit after the
   remaining Genome and Intruder multicore timeout causes are resolved.

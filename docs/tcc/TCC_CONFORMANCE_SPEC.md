# TCC Conformance Specification

This document defines the normative observable semantics and validation
obligations of `TCC_basic`. The system architecture, component behavior, and
resource constraints are documented in
[`TCC_IMPLEMENTATION_DESIGN.md`](TCC_IMPLEMENTATION_DESIGN.md),
ISA-specific contracts in
[`ISA_CONTRACT.md`](ISA_CONTRACT.md), and the final result matrix in
[`VALIDATION.md`](VALIDATION.md).

The words MUST, MUST NOT, SHOULD, and MAY are normative.

## 1. Scope

`TCC_basic` provides explicit flat transactions for x86-64 and RISC-V RV64 in
gem5 SE mode, using `TimingSimpleCPU`, the Ruby memory system, and the TCC
L1/Directory protocol.

The declared protocol builds are:

| Build suffix | Protocol | Commit arbitration |
|---|---|---|
| `TCC` | `TCC` | Basic global-token arbitration |
| `TCC_OPT` | `TCC_OPT` | Strict FIFO/fair arbitration |
| `TCC_ADAPT` | `TCC_ADAPT` | Adaptive arbitration |

`OPT` denotes the `TCC_OPT` protocol configuration, not a compiler optimization
level.

The conformance contract covers the declared build targets, the behavior in
this document, and the final evidence in `VALIDATION.md`. Additional
timing-bound, deadline, pre-token, and retry-priority command-line switches
retained in the source tree are experimental diagnostics and are not part of
this TCC_basic conformance claim.

Within the declared observation domain, the implementation MUST provide:

- speculative reads and private writes for flat transactions;
- a unique global commit token and atomic transaction-level publication;
- committed read-version validation, conflict detection, rollback, and restart;
- checkpoint restoration for the declared x86-64 and RV64 architectural state;
- finite read-set and write-buffer overflow handling;
- an ordering interface and phase barrier;
- a syscall/I/O entry boundary after which transaction rollback is forbidden;
- x86-64 transactional `lock` read-modify-write semantics;
- RV64 transactional AMO/swap and LR/SC semantics;
- serialization between compatible writes/atomics and commit-permission
  holders whose read sets protect the same line.

The following are outside the conformance claim:

- nested transactions;
- arbitrary rollback of exceptions, interrupts, syscalls, I/O, DMA, or device
  effects;
- full-system execution or privileged state not included in the explicit
  checkpoint whitelist;
- a complete RVWMO fence or memory-model implementation;
- cycle-accurate hardware equivalence, RTL correctness, or a unique hardware
  implementation;
- a machine-checked refinement proof for every unbounded C++/SLICC execution;
- unconditional starvation freedom or a general worst-case execution-time
  bound.

## 2. Primary sources

The TCC semantics are derived from:

1. L. Hammond et al., "Transactional Memory Coherence and Consistency,"
   ISCA 2004.
2. L. Hammond et al., "Programming with Transactional Coherence and
   Consistency (TCC)," ASPLOS 2004.
3. L. Hammond et al., "Transactional Coherence and Consistency: Simplifying
   Parallel Hardware and Software," IEEE Micro, 2004.

The ISCA paper defines the hardware model, the ASPLOS paper defines the
programming and transaction-order model, and the IEEE Micro article provides
corroborating exposition.

## 3. Observation domain and top-level properties

Correctness is evaluated over the committed state:

1. committed cache-line and memory values and their versions;
2. program order and read-your-writes inside one transaction;
3. the visible commit order across transactions;
4. the explicitly declared syscall/I/O and mixed transactional/
   nontransactional boundaries.

Checkpoints, read sets, write buffers, victim entries, and private atomic
results are speculative state outside the global committed observation domain.

The implementation claim consists of five top-level properties:

| ID | Property | Required committed-state behavior |
|---|---|---|
| C1 | SWMR at commit granularity | Each effective committed change has a unique writer in one commit order; two effective commit writers do not overlap |
| C2 | Data-Value | A transaction that commits MUST have observed the current committed version for every line in its read set; a stale read MUST NOT commit |
| C3 | Atomic commit | All final writes of one transaction take effect as one transaction-level unit; no committed observer may accept only a subset |
| C4 | Commit ordering | Nonempty commits form one total order; an ordered transaction MUST NOT pass an older phase |
| C5 | Rollback invisibility | An aborted transaction MUST NOT alter committed state and MUST restore its declared user-visible architectural state; irreversible effects occur only beyond an explicit irreversible boundary |

Progress is a separate constraint. The token queue, overflow path, and wakeup
mechanisms MUST not form a structural protocol deadlock, but the model does
not claim general scheduler fairness or starvation freedom.

## 4. Normative transaction behavior

### 4.1 Begin, load, store, and abort

- Begin MUST create an empty read set and private write buffer, record the
  transaction placement, and create an ISA checkpoint located after the
  begin pseudo-instruction.
- A transactional load MUST record the committed line version and return the
  committed value with the transaction's private byte overlay applied.
- A transactional store MUST update only the private byte-addressed write
  buffer and written-line set. It MUST NOT update committed L1, Directory, or
  Memory state before publication.
- Abort MUST discard the private read/write state and restore the checkpoint at
  an instruction-safe boundary.
- At most one flat transaction per core may be active.

### 4.2 Commit protocol

A successful commit MUST follow this order:

```text
acquire unique commit token
  -> validate committed read versions
  -> freeze the final write-set snapshot
  -> collect complete lines at Directory
  -> publish/invalidate at target L1 controllers
  -> install through Memory
  -> release Directory lines
  -> receive every required ACK
  -> release the commit token
```

The commit is complete only after all required acknowledgements, not when a
request is merely issued. Individual lines and messages may be transmitted in
segments, but commits of different transactions MUST NOT overlap or pass one
another.

### 4.3 Conflict and rollback

- A remote commit that intersects an active transaction's read set MUST make
  that reader observably fail before it can commit using the stale value.
- A validation failure MUST abort and restart the transaction.
- The default correctness profile stops or dooms a conflicting reader before a
  subsequent guest-visible memory operation can combine two committed
  versions in one attempt.
- Conflicts detected through WAW alone are resolved by commit order. WAR alone
  does not require rollback of the earlier reader; commit-time version
  validation remains authoritative.
- An abort MUST leave committed data unchanged and MUST produce one terminal
  outcome for the dynamic attempt.

### 4.4 Ordered transactions

- An ordered transaction MUST carry a transaction sequence and phase.
- Only the oldest active phase of a sequence MAY pass the ordering gate.
- The public phase APIs MUST initialize participants, wait for participation,
  and advance the phase without using guest shared memory as a phase barrier.
- Ordering MUST NOT alter the mandatory C1-C5 safety obligations.

### 4.5 Capacity and overflow

- A read-set capacity overflow MUST move through the victim path before the
  token-protected serialized path.
- A write-buffer or write-line overflow MUST acquire commit permission and stop
  accepting rollback-producing conflicts before it writes through to Memory.
- Overflow progress MUST preserve C1-C5. An overflow transaction that has
  produced irreversible committed-state effects MUST NOT later roll back.
- `TCC_basic` does not silently split one explicit transaction into multiple
  transactions.

### 4.6 Syscall and I/O boundary

- Input-consuming syscall or I/O behavior MUST acquire commit permission before
  the irreversible side effect occurs.
- After that boundary, the transaction MUST NOT be rolled back or retried with
  the same already-consumed input.
- Retry bookkeeping MUST reject a syscall continuation associated with an older
  transaction instance.
- File-mapped reads are permitted only when the mapped content meets the
  declared stability and replay conditions.

## 5. ISA adaptation obligations

The transaction state machine, version tracking, conflict handling, and Ruby
protocol MUST remain architecture independent. ISA-specific state MUST be
isolated behind the checkpoint and pseudo-return interface.

### 5.1 Checkpoints

The x86-64 checkpoint MUST cover all ordinary non-misc architectural register
classes, `RFLAGS`, the explicit 12-entry user-state whitelist, and PC.

The RV64 checkpoint MUST cover all ordinary non-misc integer, floating-point,
and RVV register classes, the explicit 11-entry CSR whitelist, and PC. The
constant `x0` and gem5's internal AMO temporary `Ureg0` are excluded.

The exact fields are defined in
[`ISA_CONTRACT.md`](ISA_CONTRACT.md). Privileged, unsupported, or unlisted
state is outside the declared checkpoint contract.

### 5.2 Transactional atomics

- An x86-64 transactional locked RMW MUST perform a speculative read, return
  the value through the x86 instruction path, and place the resulting new
  value only in the private write buffer.
- Transactional RV64 AMO/swap MUST operate on the committed value plus the
  current private overlay, return the old value in the ISA-defined way, and
  buffer the new value privately.
- Transactional RV64 LR MUST participate in read-set validation. A successful
  SC MUST become a private store; an architecturally failed SC MUST not issue a
  Memory store.
- The old value, ISA result state, new value, and surrounding transaction
  writes MUST roll back together on conflict.

Compatibility atomics and compatible writes outside a transaction cannot be
rolled back. Before acquiring the token, a transaction MUST wait for relevant
in-flight compatible writes. While a token holder protects a line in its read
set, a new compatible write to that line MUST NOT begin. The compatible write
remains committed, and an active reader whose version it invalidates MUST be
doomed and restarted.

### 5.3 Memory ordering

x86-64 retains gem5's x86 memory-ordering implementation with TCC's commit
order providing transaction-level visibility. RV64 basic TCC does not supply a
complete RVWMO fence implementation. Nontransactional RV64 synchronization
MUST NOT infer full RVWMO behavior solely from TCC commit serialization.

## 6. Implementation invariants

The following invariants decompose C1-C5 into executable implementation
obligations:

| ID | Invariant | Primary enforcement point |
|---|---|---|
| I-1 | Each successful transaction publishes its write set once and has one terminal result | Unique commit token, ordered publication, commit accounting, terminal-state guards |
| I-2 | A line version in a token holder's read set MUST NOT be overwritten by an earlier commit before publication | Commit-time version revalidation and token-holder checks |
| I-3 | A committed write MUST make every active reader of that line observably fail | `tccObserveCommitLine`, version advancement, and doom propagation |
| I-4 | Ordered commit order MUST remain monotone and MUST NOT pass an older phase | `tccOrderedCanCommit` and phase gate |
| I-5 | Waiting relationships MUST NOT contain a structural cycle | Token queue, overflow hold, unified wakeup paths |
| I-6 | Rollback MUST restore all declared user-visible architectural state | x86-64 and RV64 checkpoints at safe instruction boundaries |
| I-7 | Transactional atomic operations MUST be equivalent to a speculative read plus a private write | x86 locked RMW and RV64 AMO/swap/LR/SC paths |
| I-8 | Irreversible syscall side effects MUST NOT be repeated by rollback | Syscall/I/O gate, `tmIoBegin`, and transaction-sequence checking |
| I-9 | An active transaction MUST NOT silently ignore a compatible write to a line it reads | Version advancement, foreign-write observation, compatible-write serialization |
| I-10 | An overflow transaction MUST become non-abortable before it begins irreversible committed-state writes | Overflow token acquisition, protected write-through, and ACK accounting |

Mapping to the top-level properties:

| Property | Supporting invariants |
|---|---|
| C1 SWMR | I-1, I-2, I-4 |
| C2 Data-Value | I-2, I-3, I-9 |
| C3 Atomic commit | I-1, I-10 |
| C4 Commit ordering | I-1, I-4 |
| C5 Rollback invisibility | I-3, I-6, I-7, I-8, I-9, I-10 |

## 7. Required evidence

A conformance claim MUST combine the following evidence classes:

1. source-level anchors for each invariant and enforcement point;
2. online assertions and state guards;
3. directed tests that exercise both valid and invalid outcomes;
4. randomized executions projected to an independent serial-history checker;
5. bounded machine-checked transitions for abstract protocol obligations;
6. transition coverage and reachability classification where claimed;
7. real application execution with application-specific result oracles;
8. checks of transaction counters so guest `PASS` text alone is not accepted.

Passing a program MUST require more than simulator exit code 0. The evidence
MUST also reject `fatal`, `panic`, or assertion failure, check the intended
guest result or application oracle, and verify relevant transaction statistics
where the test claims to exercise a particular mechanism.

The abstract model in `util/tcc_verify` is a bounded Python state-space
exploration. It provides finite-domain evidence and is not a machine-checked
proof of every unbounded execution. The concrete trace format and projection
contract are documented in
[`util/tcc_verify/TRACE_FORMAT.md`](../../util/tcc_verify/TRACE_FORMAT.md).

The final implementation evidence is:

- x86-64: 22 semantic scenarios, three deterministic salts for the randomized
  scenario, and an eight-application STAMP matrix;
- RISC-V: 19 semantic scenarios on each of three protocol builds and an
  eight-application, three-protocol, `{2, 4, 8, 16}`-core STAMP matrix.

See [`VALIDATION.md`](VALIDATION.md) for the exact result matrix, application
oracles, and conclusion boundary.

## 8. Conformance statement

Within the declared `TCC_basic` scope, the implementation MAY be described as a
usable TCC model when all of the following hold:

- it preserves C1-C5 through I-1 to I-10;
- the same obligations are exercised by directed, randomized, abstract-model,
  and application evidence;
- each ISA's checkpoint and atomic adaptations satisfy this specification; and
- conclusions are restricted to the recorded configuration, workload, and
  platform boundaries.

No combination of finite tests is, by itself, a proof over all programs,
inputs, capacities, schedules, or unbounded C++/SLICC executions.

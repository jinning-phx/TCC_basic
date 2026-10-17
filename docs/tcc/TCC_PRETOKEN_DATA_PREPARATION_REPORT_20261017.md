# TCC pre-token commit-data preparation report (2026-10-17)

## 1. Objective

The previous FIFO implementation could acquire the global commit token and
then repeatedly fail to obtain the committed baseline for a partial cache
line.  Those retries made the token-hold interval dependent on data-source
availability, so a finite configured control allowance was not a hardware
bound.

This stage moves normal, non-overflow commit-data preparation before FIFO
admission and token acquisition.  The commit latency is now explicitly split
into

```text
L_commit_end_to_end = L_pre_admission + L_ready_service
```

where only `L_ready_service` is checked by the current FIFO WCL formula.

## 2. Implementation

Files changed:

- `src/mem/ruby/system/TCCSequencer.hh`
- `src/mem/ruby/system/TCCSequencer.cc`
- `src/mem/ruby/system/RubySystem.hh`

### 2.1 Frozen commit-data snapshot

`TCCSequencer::prepareCommitData()` builds a complete staging `DataBlock` for
every write-set line before requesting the token.  A full-line transaction
write needs no baseline read.  A partial-line write reads the committed line,
records its line version, and overlays only the transaction's modified bytes.
The temporary maps become visible as the prepared snapshot only after every
line succeeds.

The write set and packet size are frozen at the TCOMMIT boundary.  A
transactional data access after `m_commit_waiting` is a fatal invariant
violation rather than an implicit write-set extension.

### 2.2 Stable snapshot rule

Preparation is attempted only while no other core owns the global commit
path.  The global commit sequence is sampled before and after the synchronous
snapshot build to detect a commit crossing the build operation.  After the
snapshot is ready, only the versions of partial lines that actually used a
baseline are revalidated.

The global sequence is deliberately not used to invalidate an already-built
snapshot while it waits in FIFO: an unrelated commit cannot invalidate a
full-line write or an unrelated partial-line baseline.  This avoids needless
FIFO cancellation and loss of fairness.

If a required partial-line version changes before token acquisition, the
request leaves FIFO, rebuilds the snapshot, and re-enters as a newly ready
request.  If it changes after token acquisition but before any commit data is
sent, the transaction performs a recoverable conflict abort.  It no longer
terminates the simulator with `fatal`.  Once commit-data collection begins,
the existing Ruby transient states serialize ordinary reads/writes with the
collect/publish/release path.

### 2.3 Data-ready FIFO and timing definitions

For a normal non-overflow transaction the enforced order is

```text
TCOMMIT -> PREP_READY -> FIFO_ENQUEUE -> FIFO_GRANT
        -> COLLECT -> PUBLISH -> RELEASE -> COMMIT_END
```

The following statistics distinguish the two intervals:

- `m_tm_commit_wait_cycles`: TCOMMIT-to-terminal end-to-end latency;
- `m_tcc_commit_data_prepare_wait_cycles`: pre-admission preparation waits;
- `m_tcc_commit_service_wait_cycles`: ready-to-finish service segments;
- `m_tcc_commit_data_reprepares`: invalidated prepared snapshots;
- `m_tcc_commit_data_source_waits`: individual pre-token retry checks.

The checked FIFO bound is therefore conditional on readiness:

```text
WCL_ready <= (N - 1) * (H + P) + H
```

under the existing assumptions of one outstanding ready request per core,
FIFO/no-starvation arbitration, bounded token hold `H`, and bounded
release-to-next-grant gap `P`.  This is not yet a bound on full
TCOMMIT-to-finish latency because baseline preparation is not statically
bounded.

### 2.4 Overflow exception

Capacity overflow can acquire the token during transaction execution and is
therefore structurally different from the normal pre-token path.  It remains
serialized by the old overflow mechanism and is excluded from normal H/WCL
checks using `m_overflow_serialized`, including read-set overflow rather than
only write overflow.

## 3. Build and tests

### 3.1 Build

```sh
scons build/X86_TCC_OPT/gem5.opt -j8
```

Result: PASS with gem5 25.1.0.1.

### 3.2 Strict blocking TCOMMIT

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_final_blocking_20261017
```

Result: PASS.  One transaction committed, ready-service latency was 105
cycles, and both token-hold and FIFO-WCL violation counts were zero.

### 3.3 Empty followed by nonempty transaction

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_final_empty_20261017
```

Result: PASS.  Two transactions and two packets committed, but only the
nonempty transaction contributed one packet line.  There were no aborts,
reprepares, preparation waits, H violations, or FIFO-WCL violations.  This
confirms that an empty snapshot has an explicit ready state and does not leak
state into the next transaction.

### 3.4 STAMP Genome, 16 cores

Workload:

```text
genome -g64 -s8 -n64 -t16
```

Configuration: 16 `TimingSimpleCPU` cores, `X86_TCC_OPT` FIFO arbitration,
strict commit boundary, conflict backoff 8..512 cycles with core skew 7,
token-hold and FIFO-WCL checks, and zero configured control allowance.

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/stamp_genome_pretoken_p16_r2_20261017
```

Aggregate results:

| Item | Result |
|---|---:|
| Process exit | 0 |
| `simTicks` | 1,369,840,000 |
| Successful commits | 393 |
| Aborts | 80 |
| Pre-token retry checks | 41,682 |
| Preparation-wait cycles | 41,679 |
| Preparation-wait segments | 225 |
| Maximum preparation wait | 832 cycles |
| Prepared snapshots | 399 |
| FIFO enqueues / grants / cancellations | 399 / 393 / 6 |
| Ready-service segments | 399 |
| Maximum ready-service segment | 974 cycles |
| Maximum token hold | 424 cycles |
| Data-source-to-collect token control cycles | **0** |
| Unattributed token control cycles | **0** |
| H / phase / release-to-grant / FIFO-WCL violations | **0 / 0 / 0 / 0** |

A trace checker found no ordering violations:

```text
PREP_READY=399, FIFO_ENQUEUE=399, FIFO_GRANT=393, COMMIT_END=393
bad PREP->enqueue=0
bad enqueue->grant=0
bad grant->collect=0
bad grant->end=0
```

The previous under-token implementation had a maximum token hold of 612
cycles.  The new run observed 424 cycles, while `simTicks` changed from
1,370,722,500 to 1,369,840,000 (about 0.064% lower).  The different abort and
commit schedule means this pair is diagnostic evidence, not a statistically
controlled performance claim.

### 3.5 Capacity overflow control

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_capacity129_20261017
```

Result: PASS.  Four transactions committed with four line-capacity overflows
and no abort.  All four were excluded from both normal H and FIFO-WCL checks;
no bound violation was reported.

### 3.6 Partial-line and compatibility controls

| Test | Result | Evidence |
|---|---|---|
| Successive partial line | PASS | 32 commits; every untouched word preserved |
| Nontransactional RAW writer | PASS | 1 conflict abort followed by correct commit |
| Cold store vs remote commit | PASS | 32 commits; only serializable final values |
| Two-core compatibility partial write | PASS | both independent words preserved |

Result directories:

```text
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_successive_partial_20261017
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_nontransactional_writer_20261017
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_store_commit_collision_20261017
/home/bxcui/gem5/benchmarks/results/tcc_pretoken_partial2_20261017
```

## 4. Conclusions and limitations

This stage removes baseline-source retry from the normal token-hold interval
and changes FIFO admission to data-ready admission.  The observed Genome
token path has zero data-source control cycles and zero unexplained control
cycles, while the functional, partial-line, nontransactional-writer, and
overflow regressions pass.

The result proves neither a finite end-to-end commit bound nor every possible
partial-line interleaving.  Preparation can still wait for an unbounded Ruby
baseline, and the existing collision tests do not deterministically place a
write in the exact `PREP_READY`-to-grant window.  The next verification task
should add a phase-gated lost-update test that forces this window and checks
the final full cache line.  The next predictability task should replace the
one-cycle polling preparation retry with an event-driven wakeup and then
derive or explicitly exclude the remaining pre-admission delay.

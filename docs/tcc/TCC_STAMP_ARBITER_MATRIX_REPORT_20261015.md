# STAMP TCC arbitration matrix report (2026-10-15)

## 1. Executive summary

This experiment compares the Basic, strict FIFO, and single-timestamp TCC
commit arbiters on four representative STAMP applications at 4, 8, and 16
cores.  All 36 application/mode/core points completed with simulator status 0,
at least one committed transaction, and an application-specific correctness
oracle marked `PASS`.

The principal result is about predictability rather than average throughput:

- FIFO has essentially neutral aggregate execution time.  Its geometric-mean
  normalized time is 1.000261 relative to Basic, or 0.0261% overhead.
- FIFO substantially reduces the observed tail on the two cases with the
  largest Basic outliers.  At 16 cores, Genome maximum commit wait falls from
  8,019 to 1,118 cycles (-86.1%), and SSCA2 falls from 27,531 to 1,307 cycles
  (-95.3%).
- FIFO is not universally better.  At 16 cores, Kmeans maximum wait rises from
  738 to 1,116 cycles (+51.2%), while Intruder is unchanged.  The evidence
  therefore supports workload-sensitive tail improvement, not a universal
  latency reduction claim.
- Timestamp arbitration has 0.4515% geometric-mean execution-time overhead and
  produces severe head-of-line waiting on the conflict-heavy workloads.  At 16
  cores it raises maximum commit wait to 27,313 cycles for Genome, 17,758 for
  Intruder, and 4,865 for Kmeans.  Timestamp-order waiting accounts for 87.9%,
  95.5%, and 92.6% of their respective total commit-wait cycles.
- Timestamp nevertheless bounds the anomalous SSCA2/16 Basic outlier to 1,375
  cycles.  This does not make Timestamp the best general policy: 80.0% of its
  SSCA2/16 commit-wait cycles are still caused by timestamp ordering.

The current evidence therefore selects strict FIFO as the better starting
point for the project's time-predictability work.  It does not yet constitute
a formal worst-case latency proof.

## 2. Provenance and reproducibility

### 2.1 Frozen revisions

- TCC implementation and strong STAMP oracles:
  `f35faaaad5f9f52497608c7c39710f8b0e4e7a56`
- Generalized arbiter runner and rich statistics extraction:
  `07d566b341185964a1625d2b763669bf8687a4f9`
- Branch: `tcc-v25-migration`

Only documentation and experiment scripts changed between these revisions;
the TCC execution mechanisms used by the three modes were not changed.  The 12
Basic simulations are therefore reused from the frozen `f35faaa` result set,
while their existing `stats.txt` files are re-indexed with the `07d566b`
extractor.  FIFO and Timestamp contribute 24 newly executed points.

### 2.2 Result locations

Remote canonical result root:

```
/home/bxcui/gem5/gem5_v25_tcc/results/
  stamp_arbiter_oracle_matrix_07d566b_20261015/
```

Important files:

- `summary.tsv`: unified 36-point, 34-field result table.
- `manifest.txt`: commits, expected/observed row counts, uniqueness check, and
  overall status.
- `<benchmark>/summary.tsv`: the six new FIFO/Timestamp points for one app.
- `<benchmark>/manifest.txt`: per-application 6/6 validation record.
- `basic/summary.tsv`: rich re-extraction of the 12 preserved Basic points.

Local archived copies are in
`output/tcc_stamp_arbiter_matrix_20261015/`.

### 2.3 Configuration held constant

- gem5 v25 TCC branch; X86 SE mode.
- Ruby TCC memory system.
- `TimingSimpleCPU`.
- 4, 8, and 16 cores.
- Strict transaction commit boundary enabled.
- Backoff parameters: base 8 cycles, maximum 512 cycles, core skew 7 cycles.
- Identical STAMP binaries, per-application inputs, transaction boundaries,
  cache/memory parameters, and correctness oracles across the three modes.
- Basic and Timestamp use `build/X86_TCC/gem5.opt`; FIFO uses the rebuilt
  `build/X86_TCC_OPT/gem5.opt` required by the optimized protocol build.

The FIFO binary was rebuilt before the matrix because the previous executable
predated a `TCCSequencer` parameter.  The stale binary failed during
configuration, before application execution; that failure is not counted as
an arbiter result.

## 3. Workloads and oracle meaning

| Workload | Role in this matrix | Oracle condition |
|---|---|---|
| Intruder | High abort rate and conflict stress | Detected attacks equal injected attacks |
| Kmeans | Contention and repeated transactional updates | Assignments are in range, centers are finite, counts and digest are reported |
| Genome | Larger transactional graph/list activity | Match structure passes the Genome oracle |
| SSCA2 | High commit volume and arbitration-tail stress | Graph structure is valid and directed/undirected edge counts match |

SSCA2 graph hashes may differ across legal parallel schedules.  The SSCA2
oracle therefore validates structural invariants and edge counts rather than
requiring bit-identical hashes.  The matrix proves successful execution under
the stated application oracles; it is not a proof of deterministic output
ordering.

## 4. Metrics and formulas

For a mode `X` compared with Basic at the same workload and core count:

```
execution overhead(X) = (simTicks_X / simTicks_Basic - 1) * 100%
speedup(X)             = simTicks_Basic / simTicks_X
abort rate             = aborts / (commits + aborts)
```

The aggregate normalized time is the geometric mean of
`simTicks_X / simTicks_Basic` over the 12 workload/core pairs.

`p95_commit_wait_upper` and `p99_commit_wait_upper` are upper bounds of the
selected gem5 histogram bins, not exact sampled percentiles.  The exact maximum
is reported separately as `max_commit_wait_cycles`.

The extracted blocking hierarchy includes:

- total, average, p95-bin, p99-bin, and maximum commit wait;
- collect/data, publish, and release phase totals and maxima;
- network-wait observations;
- FIFO token-blocker observations, blocker switches, blocker wait, and maximum
  blocker wait;
- timestamp-order waits, accumulated timestamp wait, affected transactions,
  and maximum timestamp wait;
- aborts and conflict-recovery samples.

## 5. Correctness result

The unified manifest reports:

```
expected=36
rows=36
passes=36
unique_points=36
field_counts=34,
overall=PASS
```

The repository checker/model suite was also run after the runner changes:
31/31 tests passed.  This includes rejection tests for illegal phase order,
dirty reads, stale commits, post-linearization aborts, and non-monotonic commit
order, plus exhaustive completion checks for all modeled arbiters.

This establishes regression and application-level evidence.  It does not turn
the finite matrix into an exhaustive proof of all hardware executions.

## 6. Performance and observed tail

### 6.1 Sixteen-core comparison

| App | Mode | simTicks vs Basic | Abort rate (Basic -> mode) | p99-bin upper (Basic -> mode) | Max wait (Basic -> mode) |
|---|---:|---:|---:|---:|---:|
| Genome | FIFO | +0.25% | 17.95% -> 15.85% | 8,031 -> 1,119 (-86.1%) | 8,019 -> 1,118 (-86.1%) |
| Genome | Timestamp | +1.51% | 17.95% -> 20.93% | 8,031 -> 27,327 (+240.3%) | 8,019 -> 27,313 (+240.6%) |
| Intruder | FIFO | 0.00% | 59.75% -> 59.75% | 3,215 -> 3,215 | 3,203 -> 3,203 |
| Intruder | Timestamp | +0.91% | 59.75% -> 74.60% | 3,215 -> 17,759 (+452.4%) | 3,203 -> 17,758 (+454.4%) |
| Kmeans | FIFO | +0.01% | 56.30% -> 60.48% | 751 -> 1,119 (+49.0%) | 738 -> 1,116 (+51.2%) |
| Kmeans | Timestamp | +0.26% | 56.30% -> 73.67% | 751 -> 4,879 (+549.7%) | 738 -> 4,865 (+559.2%) |
| SSCA2 | FIFO | -0.54% | 0.59% -> 0.66% | 5,871 -> 991 (-83.1%) | 27,531 -> 1,307 (-95.3%) |
| SSCA2 | Timestamp | -0.52% | 0.59% -> 0.66% | 5,871 -> 1,023 (-82.6%) | 27,531 -> 1,375 (-95.0%) |

### 6.2 All twelve workload/core pairs

| Mode | Geometric-mean normalized time | Aggregate interpretation |
|---|---:|---|
| FIFO | 1.000261 | 0.0261% overhead; effectively performance-neutral |
| Timestamp | 1.004515 | 0.4515% overhead |

FIFO's effect depends on workload and concurrency:

- Genome: maximum wait changes by -34.1%, -35.6%, and -86.1% at 4, 8, and
  16 cores.
- Intruder: maximum wait is unchanged at 4 and 16 cores and unchanged at the
  measured maximum for 8 cores, although abort count changes slightly.
- Kmeans: maximum wait changes by +3.0%, +70.5%, and +51.2%.
- SSCA2: maximum wait changes by -37.0%, -45.5%, and -95.3%.

Therefore, the valid claim is that FIFO removes severe opportunistic-arbitration
outliers in Genome and SSCA2 with negligible aggregate runtime cost.  It is not
valid to claim FIFO lowers every workload's latency.

## 7. Blocking diagnosis

At 16 cores, the portion of total commit-wait cycles directly attributed to
the selected arbitration rule is:

| App | FIFO token-blocker share | Timestamp-order share |
|---|---:|---:|
| Genome | 49.8% | 87.9% |
| Intruder | 19.2% | 95.5% |
| Kmeans | 55.6% | 92.6% |
| SSCA2 | 79.5% | 80.0% |

The Timestamp result is a concrete head-of-line-blocking diagnosis.  A younger
transaction that is ready to publish cannot pass an older active transaction,
so age ordering dominates wait time in the conflict-heavy applications.  This
is the cost of enforcing the chosen single-timestamp priority rule; it is not a
functional correctness failure.

FIFO's blocker maximum remains much smaller than the complete commit-wait
maximum in the improved Genome/SSCA2 cases.  This indicates that the remaining
tail must also be decomposed across collect, publish, release, network, abort,
and synchronization paths; token ownership alone is not the whole WCL.

## 8. Conclusions and claim boundary

The experiment proves the following for the tested executions:

1. Basic, FIFO, and Timestamp all preserve the four application-specific
   correctness oracles at 4/8/16 cores.
2. The instrumentation distinguishes arbitration mechanisms and blocking
   sources rather than merely counting commits.
3. FIFO is nearly throughput-neutral and can sharply reduce observed maximum
   commit wait on workloads with large Basic outliers.
4. Single-timestamp arbitration introduces measurable head-of-line blocking
   and is not the preferred general policy for the present implementation.

The experiment does not prove:

- a universal FIFO performance improvement;
- a formal, input-independent WCL bound;
- starvation freedom for an unbounded request stream solely from these runs;
- deterministic application output order;
- equivalence of all possible implementation traces to the TCC papers.

## 9. Next minimum viable stage

The next stage should turn the empirical FIFO result into a hardware-checkable
predictability argument:

1. Make FIFO admission and simultaneous-arrival tie-breaking explicit:
   enqueue cycle first, then core ID; one outstanding commit request per core.
2. Add per-request queue depth at admission, number of grants ahead, eligibility
   cycle, grant cycle, token-hold cycles, and service-completion cycle.
3. Check the runtime invariant that no later FIFO entry is granted before an
   earlier eligible entry, and that each grant either completes or follows an
   explicitly modeled abort/retry transition.
4. Separate the observed latency into queueing, collect, publish, release,
   network, and retry terms, then test a bound of the form
   `L_commit <= Q_ahead * (H + P) + H_local` under stated finite-queue and
   bounded-service assumptions.
5. Run the finalized FIFO policy on all eight oracle-equipped STAMP
   applications at 2/4/8/16 cores and report p99-bin upper bounds and exact
   maxima alongside average performance.

This sequence matches the project's revised priority: first establish a clear
and testable timing model, then optimize average performance without weakening
the bound or correctness semantics.

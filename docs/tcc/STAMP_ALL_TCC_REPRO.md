# STAMP all-benchmark TCC reproduction

This workflow ports and builds all eight STAMP applications, then runs a bounded
Basic-TCC correctness profile. It is a validation profile, not a performance
claim about the full STAMP reference inputs.

## 1. Prepare a clean STAMP tree

Starting from the downloaded archive:

```bash
cd /path/to/gem5_v25_tcc
STAMP_ARCHIVE=/path/to/stamp-gold-master.zip \
DEST_DIR=/path/to/stamp-gold-tcc-clean \
BUILD_LOG_ROOT="$PWD/results/stamp_prepare" \
util/tcc_experiments/stamp/prepare_stamp_tcc.sh
```

The command applies `stamp-gold-gem5-tcc.patch` and builds Bayes, Genome,
Intruder, Kmeans, Labyrinth, SSCA2, Vacation, and Yada. It refuses to overwrite
an existing destination.

For an already extracted tree, set only `STAMP_ROOT`.

## 2. Run all applications

```bash
STAMP_ROOT=/path/to/stamp-gold-tcc-clean/stamp-gold-master \
CORES='2 4 8 16' TIMEOUT=10m \
OUT_ROOT="$PWD/results/stamp_all_basic" \
util/tcc_experiments/stamp/run_stamp_all_basic.sh
```

The runner fixes the model to the Basic global-token arbiter, enables the strict
commit boundary and default eager conflict restart, and uses `TimingSimpleCPU`
plus Ruby/TCC. It also enables deterministic retry backoff (base 8, maximum
512, per-core skew 7 cycles). It records exact commands, console output,
`stats.txt`, application validation status, and a tab-separated summary.
Deferred conflict restart is not a valid STAMP correctness profile.

Prepared inputs are stored at the fixed repository-relative path
`results/stamp_inputs`, gem5 is launched from `GEM5_ROOT`, and guest arguments
use relative input names. Do not move those names between compared runs: STAMP
heap/cache-line layout can change when an absolute input pathname in `argv`
changes, materially changing transaction conflicts. `OUT_ROOT` is now only an
output location and no longer changes the guest input pathname.

The GEM5_TCC adapter ends a successful SE run at `TM_SHUTDOWN` with
`fflush(NULL); _exit(0)`. The `exit_group` syscall path avoids both the
out-of-scope pthread teardown and the address-invocation form of `m5_exit`,
which was not stable in several 8/16-core runs. STAMP reaches this boundary
only after printing and flushing its application oracle. The validation does
not claim to validate allocator destruction or pthread-pool teardown.

The bounded inputs are deliberately small:

- Bayes: 4 variables, 16 records;
- Genome: gene 64, segment 8, 64 segments;
- Intruder: 8 flows, 50% attacks (ensures a nonzero detection oracle with seed 1);
- Kmeans: official `color100`, 4 clusters, one fixed iteration;
- Labyrinth: deterministic 8x8x2 four-path input;
- SSCA2: scale 13, seed 0;
- Vacation: 256 relations, 64 transactions;
- Yada: official `spiral.2` input.

A PASS requires simulator exit 0, at least one committed TCC transaction, no
fatal/assertion marker, and an exact application-specific `TCC_ORACLE` marker.
Bayes checks acyclicity; Genome checks exact reconstruction; Intruder checks
found attacks equal generated attacks; Kmeans checks assignment ranges and
finite centers and emits an assignment hash; Labyrinth checks routed paths;
SSCA2 checks graph prefix indexes and endpoint ranges and emits a graph hash;
Vacation runs its table invariant checker; and Yada now runs the real
`mesh_check` that upstream had compiled out.

## Current reproduced scope

The following results use the same default eager-conflict correctness mode:

| Application | Reproduced scope | Status | Evidence |
|---|---:|---|---|
| Bayes | 2 cores | PASS | 115 commits, 25 aborts |
| Genome | 2 cores | PASS | 233 commits, 5 aborts; reconstructed sequence matches |
| Intruder | 2 cores | PASS | 122 commits, 6 aborts; 10 attacks generated and found |
| Kmeans | 2 cores | PASS | 135 commits, 7 aborts |
| Labyrinth | 2 cores | PASS | 12 commits, 3 aborts; output verification passed |
| SSCA2 | 2 cores | PASS | 47,259 commits, 9 aborts |
| Vacation | 2 cores | PASS | 256 commits, 0 aborts |
| Yada | 2 cores | PASS* | 51 commits, 1 abort; completion oracle only |

The eight two-core PASS results are stored under:

- `results/stamp_all_default_eager_p2_20261009`;
- `results/stamp_labyrinth_fixed_input_p2_20261009`;
- `results/stamp_ssca2_default_eager_p2_20261009`;
- `results/stamp_genome_partition_fix_p2_20261010`;
- `results/stamp_intruder_a50_n16_p2_20261010`;
- `results/stamp_genome_intruder_clean_patch_p2_20261010` (fresh ZIP + tracked patch).

Genome originally timed out because its parallel-work partitioning preprocessor
conditions recognized only `HTM` and `STM`, not `GEM5_TCC`. Consequently both
threads processed every bucket and exhausted `constructEntries`. The tracked
adapter patch now classifies `GEM5_TCC` as a transactional parallel backend at
all three Genome partition sites. Intruder's former 64-flow point was making
steady progress but exceeded the bounded host timeout; the 16-flow/50%-attack
input completes and retains a nonzero application oracle. Bayes additionally
passes a smaller bounded four-core input in
`results/stamp_bayes_p4_default_fixed_tiny_20261009`.

Therefore this stage demonstrates that all eight STAMP applications have been
ported, built, and passed the bounded two-core output oracle in the current
correctness mode. It does **not** demonstrate an all-application 2/4/8/16-core
matrix. That matrix is the next experiment and must use one frozen commit.

## Scale-out status (2026-10-10)

The fresh-ZIP adapter build passes for all eight applications. With the Basic
arbiter, strict commit boundary, eager conflict restart, and the bounded inputs
above, the current scale-out evidence is:

| Cores | PASS | FAIL/timeout | Not run |
|---:|---|---|---|
| 2 | 7 in the latest shutdown-boundary rerun | Genome timed out in that rerun; an earlier clean-patch run passed with a matching sequence | 0 |
| 4 | Genome, Intruder, Kmeans, Labyrinth, SSCA2, Vacation, Yada | Bayes timed out | 0 |
| 8 | Labyrinth, Vacation, Yada | Genome result mismatch/crash in an earlier run; Intruder crashed; Kmeans and SSCA2 timed out | Bayes (stopped after its 4-core timeout) |
| 16 | Labyrinth, Vacation, Yada | Genome timed out; an earlier run printed a matching sequence before teardown failed | Bayes, Intruder, Kmeans, SSCA2 |

Vacation and Yada at eight cores previously printed correct output and then
faulted in pthread cleanup. After the explicit `m5_exit` shutdown boundary they
both pass: Vacation has 256 commits and 4 aborts; Yada has 81 commits and 27
aborts. This isolates and repairs a simulation-exit problem without changing
transaction execution or accepting an incorrect application oracle.

The same adapter also passes selected 16-core points: Labyrinth records 40
commits/50 aborts, Vacation 256/12, and Yada 97/66. These are bounded
correctness points, not proof of full-matrix scalability.

Timeouts do not have a final `stats.txt`; the runner now reports their metric
fields as `NA` rather than presenting missing data as zero. The high-core
timeouts and pre-oracle crashes remain open progress/correctness issues, not
performance results.

## Fixed-layout arbitration diagnostic

Kmeans at eight cores was also run with a common relative input pathname and a
3-billion-tick observation window. None of the three arbiters completed in that
window:

| Arbiter | Commits at 3B ticks | Aborts | Abort rate | Timestamp-order waits |
|---|---:|---:|---:|---:|
| Basic | 135 | 129 | 48.86% | 0 |
| FIFO | 112 | 47 | 29.56% | 0 |
| Timestamp | 13 | 13 | 50.00% | 19 |

A repeated Basic run in a different `OUT_ROOT` reproduced exactly 135 commits
and 129 aborts, confirming that the fixed guest input pathname removed the
previous output-directory artifact. The timestamp result reveals head-of-line
blocking: an old transaction that is still executing prevents younger
commit-ready transactions from committing. Therefore lower abort rate, strict
age order, or a single successful run is not sufficient evidence of predictable
progress.

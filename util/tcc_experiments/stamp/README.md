# STAMP on gem5 TCC

This directory records the reproducible STAMP port and experiment entry points.

## Source provenance

- Archive: `stamp-gold-master.zip`
- SHA-256: `8f372cbc177e85582abab4d1be3488fb7ff12fd27b7da37ac811a295b0d2af88`
- Upstream tree name: `stamp-gold-master`

Apply the port from the extracted STAMP root:

```sh
git apply /path/to/gem5/util/tcc_experiments/stamp/stamp-gold-gem5-tcc.patch
git apply /path/to/gem5/util/tcc_experiments/stamp/stamp-output-oracles.patch
make -C kmeans -f Makefile.tcc -j
make -C ssca2 -f Makefile.tcc -j
```

Prefer `prepare_stamp_tcc.sh`, which applies both patches, rejects a stale
shutdown adapter, builds all eight applications, and records both patch hashes.

`run_stamp_all_basic.sh` keeps Basic as its default for compatibility but also
accepts `MODE=fifo` and `MODE=timestamp`. It applies the same application
oracles and exports commit-wait percentiles, per-phase maxima, timestamp-order
waits, token-blocker attribution, conflict-recovery maxima, strict-FIFO queue
admission/grant/cancellation counts, queue depth and wait, and commit-token hold
time.  It also records the backlogged token-release-to-next-grant service gap,
which is the measured `P` term in the analytic FIFO latency bound.  Empty-queue
application time is excluded from `P`.  Publish wait is further split into the
directory-install acknowledgement path and the multicast-L1 acknowledgement
path, including maximum per-transaction fanout and which path completed last.
For strict FIFO, the runner therefore exposes the conservation check
`fifo_enqueues = fifo_grants + fifo_cancellations`; token-hold samples count
granted attempts, including attempts that later abort. Use
`run_stamp_arbiter_oracle_matrix.sh` for a checked Basic/FIFO/Timestamp matrix.

The oracle patch also fixes three source-level defects exposed by the stronger
checks: Kmeans did not copy `membership` to its public assignment output,
Kmeans tested a pointer rather than the pointed-to cluster count, and SSCA2's
parallel exclusive scan omitted the last element of each preceding partition.

Set `GEM5_ROOT` when gem5 is not at `/home/bxcui/gem5/gem5_v25_tcc`.

## Kmeans matrix

```sh
STAMP_ROOT=/path/to/stamp-gold-master \
OUT_ROOT=/path/to/results \
util/tcc_experiments/stamp/run_kmeans_matrix.sh
```

The matrix is low/high input x 4/8/16 cores x Basic/FIFO/Timestamp. Runs are
sequential to avoid host contention. Existing successful points are skipped.
Use `TIMEOUT=12m` to change the per-point limit.

The iteration-reporting patch adds a post-simulation
`KMEANS_ITERATIONS: <count>` line without changing transaction boundaries.
The summarizer records it as `kmeans_iterations`. Do not attribute a simTicks
difference to the arbiter when the compared runs completed different numbers
of Kmeans iterations; use a fixed-work experiment or compare equal-iteration
runs.

For an arbiter comparison with identical algorithmic work, set a positive
iteration count and use a new result directory:

```sh
FIXED_ITERATIONS=3 \
STAMP_ROOT=/path/to/stamp-gold-master \
OUT_ROOT=/path/to/fixed-results \
util/tcc_experiments/stamp/run_kmeans_matrix.sh
```

`FIXED_ITERATIONS=0` keeps the original convergence-controlled behavior.

The STAMP kmeans output is floating-point and scheduling dependent. Exact output
hashes are diagnostic only; correctness requires normal completion and, for
strong validation, a tolerance-based comparison with a non-transactional
reference.

## SSCA2 port status

`ssca2/Makefile.tcc` is included in the patch. Build it before running the
matrix:

```sh
make -C /path/to/stamp-gold-master/ssca2 -f Makefile.tcc -B -j
```

Run the Basic/FIFO/Timestamp matrix with:

```sh
STAMP_ROOT=/path/to/stamp-gold-master \
OUT_ROOT=/path/to/ssca2-results \
util/tcc_experiments/stamp/run_ssca2_matrix.sh
```

The default input is the simulated-run configuration recommended by STAMP:

```sh
--options="-s13 -i1.0 -u1.0 -l3 -p3 -t<cores>"
```

The SSCA2 seed patch adds `-r <seed>` while preserving the upstream default
seed of zero. Set `SEED=1` (or another non-negative integer) to generate a
different deterministic graph. Non-zero seeds are included in the result
directory name and the CSV `seed` column:

```sh
SEED=1 CORES=16 MODES="basic fifo" \
STAMP_ROOT=/path/to/stamp-gold-master \
OUT_ROOT=/path/to/ssca2-results \
util/tcc_experiments/stamp/run_ssca2_matrix.sh
```

Do not reduce the scale below 13 for this source tree: `-s10` reproducibly
corrupts the allocator in both the native sequential build and gem5, so it is
not a valid TCC smoke test.

The runner writes both `simulator.exit.status` and `validation.status`. A point
passes only when gem5 exits normally, Kernel 1 and the whole application print
their completion markers, the log contains no assertion/fatal/panic marker,
and at least one transaction commits. This avoids treating gem5's normal exit
after an application abort as a successful benchmark run.

An initial Basic TCC smoke run with 2 cores and scale 13 completed Kernel 1,
recorded 47,259 commits, 8 aborts, and an abort rate of 0.0169%. Abort counts
are scheduling-sensitive, so correctness is based on application completion
and graph/output invariants rather than an exact abort count.

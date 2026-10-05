# STAMP on gem5 TCC

This directory records the reproducible STAMP port and experiment entry points.

## Source provenance

- Archive: `stamp-gold-master.zip`
- SHA-256: `8f372cbc177e85582abab4d1be3488fb7ff12fd27b7da37ac811a295b0d2af88`
- Upstream tree name: `stamp-gold-master`

Apply the port from the extracted STAMP root:

```sh
git apply /path/to/gem5/util/tcc_experiments/stamp/stamp-gold-gem5-tcc.patch
git apply \
  /path/to/gem5/util/tcc_experiments/stamp/stamp-kmeans-iteration-reporting.patch
git apply \
  /path/to/gem5/util/tcc_experiments/stamp/stamp-kmeans-fixed-iterations.patch
make -C kmeans -f Makefile.tcc -j
make -C ssca2 -f Makefile.tcc -j
```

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

`ssca2/Makefile.tcc` is included in the patch. The following Basic TCC smoke
configuration was reproduced with 1 and 2 cores:

```sh
--options="-s13 -i1.0 -u1.0 -l3 -p3 -t<cores>"
```

Both runs completed Kernel 1. The 1-core run recorded 47,257 commits and zero
aborts; the 2-core run recorded 47,259 commits and 14 aborts. This establishes
initial executable integration, not yet the full 4/8/16-core arbiter matrix.

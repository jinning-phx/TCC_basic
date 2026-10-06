# SPLASH-3 experiments for the independent TCC protocol

These scripts run transactional SPLASH-3 LU and FFT on gem5 v25 in SE mode.
They require an external SPLASH-3 source tree; benchmark sources and result
directories are intentionally not placed in the gem5 repository.

## Transaction boundaries

- LU: one transaction per `lu0`, `bdiv`, `bmodd`, or `bmod` data-block
  operation.
- FFT: one transaction per column FFT/copy and per transpose sub-row.
- pthread creation and barriers remain outside transactions.
- The chosen boundaries keep the observed write set below the default 8 KiB
  TCC private write buffer.

The `splash3_overlay` directory contains the exact source overlays used for
the experiments. Prepare a copied SPLASH-3 tree with:

```sh
SPLASH3_ROOT=/path/to/Splash-3-TCC ./prepare_splash3_tcc.sh
```

Run the default 2/4/8/16-core matrices with:

```sh
./run_splash3_lu_tcc.sh
./run_splash3_fft_tcc.sh
```

Each result point contains `command.txt`, `console.log`, `host_time.txt`,
`stats.txt`, `config.ini`, and `config.json`. Generate a CSV with:

```sh
python3 summarize_splash3_tcc.py /path/to/result-root > summary.csv
```

The checked experiment inputs are LU `-n128 -b16 -t` and FFT `-m12 -t`.
They are reduced simulation inputs, not claims for the full recommended
SPLASH-3 input sizes.

## Commit-arbiter scaling diagnostic

Build and run the independent pthread commit-contention test with:

```sh
MODES="basic fifo adaptive" CORES="2 4 8 16" \
    RUN_TIMEOUT=30s ./run_tcc_arbiter_scaling.sh
```

The script builds `tests/tm/tcc_arbiter_pthread_v25.c` as a static binary and
writes a tab-separated summary.  See `ARBITER_SCALING_RESULTS.md` for the
SPLASH-3 scaling results, timeout snapshots, and the current liveness finding.

## Commit-wait tail latency

`TCCSequencer` records a fixed-bin commit-wait distribution independently for
every core.  Extract the per-core rows and the correctly merged `all` row with:

```sh
python3 extract_tcc_commit_tail.py /path/to/stats.txt
```

The P95, P99, and P99.9 columns are nearest-rank estimates.  Each value is the
inclusive upper bound of the 16-cycle bucket containing that rank; the maximum
column remains the exact observed maximum.  The fixed range is 0--65,536
cycles.  If a percentile falls in the overflow bucket, the exact maximum is
reported as a conservative upper bound.  `samples_match` must be `PASS`, which
checks that distribution samples equal transactions entering commit wait.

These finite-trace percentiles and maxima characterize observed tail latency;

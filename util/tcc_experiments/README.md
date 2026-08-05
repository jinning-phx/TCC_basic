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

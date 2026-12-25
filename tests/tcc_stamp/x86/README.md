# x86-64 STAMP application validation

`run_matrix.sh` builds and runs the bounded-input STAMP matrix on
`build/X86_TCC_OPT/gem5.opt`.

The default matrix contains:

- eight applications: Bayes, Genome, Intruder, Kmeans, Labyrinth, SSCA2,
  Vacation, and Yada;
- core counts 2, 4, 8, and 16;
- 32 multi-core functional points;
- eight one-core reference runs, reported separately;
- application-specific output oracles;
- commit, abort, conflict-abort, and simulated-time accounting.

Run the complete matrix:

```bash
X86_STAMP_OUT="/tmp/tcc_x86_stamp_matrix_$(date +%Y%m%d-%H%M%S)"
tests/tcc_stamp/x86/run_matrix.sh "$X86_STAMP_OUT"
```

The runner builds `util/m5/build/x86/out/libm5.a` when necessary, rebuilds the
eight `stamp/<application>/<application>.tcc` binaries, and writes logs,
`stats.txt`, `summary.tsv`, `core_activity.tsv`, and `manifest.txt` below the
selected output directory.

Useful environment variables are:

- `X86_STAMP_TARGET`: model target, default `X86_TCC_OPT`;
- `X86_STAMP_CPUS`: space-separated core counts, default `2 4 8 16`;
- `X86_STAMP_APPS`: application subset;
- `X86_STAMP_TIMEOUT`: per-run timeout in seconds, default `1200`;
- `X86_STAMP_SKIP_BUILD=1`: use already built binaries.

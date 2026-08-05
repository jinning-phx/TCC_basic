# SPLASH-3 TCC results (gem5 25.1.0.1)

## Correctness

All LU and FFT runs at 2, 4, 8, and 16 cores passed the benchmark's final
answer check. The existing TCC visibility and clone-conflict regressions also
passed after the directory input-rank fix. The conflict test recorded one
remote conflict, one conflict abort, rollback/re-execution, and a correct
commit.

## Basic TCC scaling

`speedup_vs_p2 = p2_simTicks / current_simTicks`.

| Benchmark | Cores | simTicks | Speedup vs 2 cores | Commits | Aborts | Commit bytes |
|---|---:|---:|---:|---:|---:|---:|
| LU n128 | 2 | 10,294,415,000 | 1.000 | 204 | 0 | 489,488 |
| LU n128 | 4 | 8,249,259,500 | 1.248 | 204 | 0 | 489,312 |
| LU n128 | 8 | 7,170,256,000 | 1.436 | 204 | 0 | 489,208 |
| LU n128 | 16 | 6,556,457,000 | 1.570 | 204 | 0 | 489,112 |
| FFT m12 | 2 | 5,460,789,500 | 1.000 | 1,152 | 0 | 1,056,768 |
| FFT m12 | 4 | 4,143,101,000 | 1.318 | 1,920 | 0 | 1,056,768 |
| FFT m12 | 8 | 3,527,157,000 | 1.548 | 3,456 | 0 | 1,056,768 |
| FFT m12 | 16 | 3,442,429,500 | 1.586 | 6,528 | 0 | 1,056,768 |

The transaction count in FFT grows with core count because the transpose is
split into per-core sub-row transactions; total packet lines and bytes remain
nearly constant. Neither benchmark caused a read-set or write-buffer overflow.

## Conventional MESI Two-Level reference

`relative_speed = MESI_simTicks / TCC_simTicks`; values below 1 mean TCC is
slower. `overhead = TCC_simTicks / MESI_simTicks - 1`.

| Benchmark | Cores | MESI simTicks | TCC simTicks | Relative speed | TCC overhead |
|---|---:|---:|---:|---:|---:|
| LU n128 | 2 | 10,110,458,500 | 10,294,415,000 | 0.982 | 1.82% |
| LU n128 | 4 | 8,017,959,500 | 8,249,259,500 | 0.972 | 2.88% |
| LU n128 | 8 | 6,889,871,500 | 7,170,256,000 | 0.961 | 4.07% |
| LU n128 | 16 | 6,207,168,000 | 6,556,457,000 | 0.947 | 5.63% |
| FFT m12 | 2 | 5,209,648,500 | 5,460,789,500 | 0.954 | 4.82% |
| FFT m12 | 4 | 3,956,062,500 | 4,143,101,000 | 0.955 | 4.73% |
| FFT m12 | 8 | 3,349,601,000 | 3,527,157,000 | 0.950 | 5.30% |
| FFT m12 | 16 | 3,147,094,500 | 3,442,429,500 | 0.914 | 9.38% |

This is a system-level reference, not an isolated protocol-overhead result:
the MESI configuration has a 2 MiB, 8-way L2, while the independent TCC
configuration uses private L1 caches and an authoritative memory endpoint.
The CPU model, clock, L1 sizes, memory size, benchmark input, and core count
match. A strict protocol-only comparison requires a matched cache hierarchy.

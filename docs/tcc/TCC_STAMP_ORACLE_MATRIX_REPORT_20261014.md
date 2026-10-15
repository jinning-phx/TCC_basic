# STAMP application-oracle validation report

Date: 2026-10-14

## Objective

Replace completion-marker validation with data-dependent application oracles,
then run the Basic TCC bounded correctness profile at 2, 4, 8, and 16 cores.
This is a correctness and integration matrix, not a full-input performance
comparison.

## Validation rule

Every PASS requires all of the following:

1. gem5 exits with status zero;
2. at least one TCC transaction commits;
3. the log contains no assertion, fatal, panic, core-dump, or invalid-oracle
   marker;
4. an exact application-specific `TCC_ORACLE` is present.

The TSV records the oracle itself, simulator status, `simTicks`, commits,
aborts, abort rate, maximum commit wait, phase waits, network waits, and
timestamp-order waits.

## Oracle coverage

| Application | Oracle |
|---|---|
| Bayes | Learned network is acyclic |
| Genome | Reconstructed sequence exactly matches the generated gene |
| Intruder | Detected attack count equals generated attack count and is nonzero |
| Kmeans | Every assignment is in range, all centers are finite, assignment hash emitted |
| Labyrinth | Routed paths pass `maze_checkPaths` |
| SSCA2 | CSR-style prefix indexes and endpoints are valid, graph hash emitted |
| Vacation | Built-in reservation/customer table invariants pass |
| Yada | Real `mesh_check` passes: element count, angles, and connectivity |

## Defects found before the final matrix

The stronger oracle rejected runs previously described as complete:

- Kmeans compared `new_centers_len[i]` (a pointer) with zero instead of
  `*new_centers_len[i]`, allowing division by zero for an empty cluster.
- Kmeans freed its internal `membership` vector without copying it to the
  documented `cluster_assign` output.
- SSCA2's parallel exclusive scan propagated `result[end-1]` to the next
  partition but omitted `input[end-1]`; the first observed mismatch was vertex
  4096 at two cores, short by four edges.
- The tracked adapter and the live STAMP tree had drifted: the live
  `TM_SHUTDOWN` was a no-op. Correct outputs could therefore be followed by
  allocator/pthread teardown crashes. The adapter now flushes and uses the SE
  `exit_group` path (`_exit(0)`), and the prepare script rejects this drift.

All pre-fix logs remain under `results/stamp_oracle_smoke_20261014`,
`results/stamp_oracle_matrix_20261014`, and the focused diagnostic directories.
They are negative evidence, not PASS results.

## Final configuration

- gem5: 25.1.0.1, `build/X86_TCC/gem5.opt`
- CPU: `TimingSimpleCPU`
- memory system: Ruby/TCC
- arbiter: Basic global commit token
- commit boundary: strict
- conflict handling: eager abort/retry
- retry backoff: base 8, maximum 512, core skew 7 cycles
- cores: 2, 4, 8, 16
- bounded inputs: Bayes 4 variables/16 records; Genome 64/8/64; Intruder
  8 flows/50% attacks; Kmeans color100/4 clusters/one iteration; Labyrinth
  8x8x2/four paths; SSCA2 scale 13/seed 0; Vacation 256 relations/64
  transactions; Yada spiral.2.

## Final result

The final frozen-commit matrix and exact statistics are recorded in
`results/stamp_oracle_final_20261014/summary.tsv`. The result table is filled
from that file after the frozen-commit run; historical result directories are
not mixed into the final summary.

## Claim boundary

A complete matrix demonstrates that the tested Basic-TCC configuration runs
all eight bounded STAMP applications to their data-dependent oracle at each
core count. It does not prove all inputs, all interleavings, FIFO/Timestamp
arbiters, starvation freedom, or a whole-program worst-case latency bound.

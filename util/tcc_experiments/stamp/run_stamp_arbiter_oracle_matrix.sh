#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "$SCRIPT_DIR/../../.." && pwd)}
OUT_ROOT=${OUT_ROOT:-$GEM5_ROOT/results/stamp_arbiter_oracle_matrix}
MODES=${MODES:-"basic fifo timestamp"}
BENCHMARKS=${BENCHMARKS:-"intruder kmeans genome ssca2"}
CORES=${CORES:-"4 8 16"}
TIMEOUT=${TIMEOUT:-20m}

mkdir -p "$OUT_ROOT"
failed=0
for mode in $MODES; do
  mode_root="$OUT_ROOT/$mode"
  if ! MODE="$mode" OUT_ROOT="$mode_root" BENCHMARKS="$BENCHMARKS" \
      CORES="$CORES" TIMEOUT="$TIMEOUT" \
      "$SCRIPT_DIR/run_stamp_all_basic.sh"; then
    failed=1
  fi
done

first=1
for mode in $MODES; do
  summary="$OUT_ROOT/$mode/summary.tsv"
  [[ -f $summary ]] || continue
  if (( first )); then
    head -n 1 "$summary" > "$OUT_ROOT/summary.tsv"
    first=0
  fi
  tail -n +2 "$summary"
done | sort -k1,1 -k2,2 -k3,3n >> "$OUT_ROOT/summary.tsv"

expected_modes=$(wc -w <<< "$MODES")
expected_benchmarks=$(wc -w <<< "$BENCHMARKS")
expected_cores=$(wc -w <<< "$CORES")
expected=$((expected_modes * expected_benchmarks * expected_cores))
rows=$(($(wc -l < "$OUT_ROOT/summary.tsv") - 1))
passes=$(awk -F '\t' 'NR>1 && $4=="PASS" {n++} END {print n+0}' "$OUT_ROOT/summary.tsv")
unique=$(tail -n +2 "$OUT_ROOT/summary.tsv" | cut -f1-3 | sort -u | wc -l)

{
  echo "commit=$(git -C "$GEM5_ROOT" rev-parse HEAD)"
  echo "modes=$MODES"
  echo "benchmarks=$BENCHMARKS"
  echo "cores=$CORES"
  echo "expected=$expected"
  echo "rows=$rows"
  echo "passes=$passes"
  echo "unique_points=$unique"
  echo "overall=$([[ $failed -eq 0 && $rows -eq $expected && $passes -eq $expected && $unique -eq $expected ]] && echo PASS || echo FAIL)"
} > "$OUT_ROOT/manifest.txt"

[[ $failed -eq 0 && $rows -eq $expected && $passes -eq $expected && $unique -eq $expected ]]

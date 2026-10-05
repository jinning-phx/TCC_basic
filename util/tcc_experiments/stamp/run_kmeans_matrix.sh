#!/usr/bin/env bash
set -euo pipefail
GEM5_ROOT=${GEM5_ROOT:-$(cd "$(dirname "$0")/../../.." && pwd)}
STAMP_ROOT=${STAMP_ROOT:?set STAMP_ROOT to the patched STAMP root}
OUT_ROOT=${OUT_ROOT:-$GEM5_ROOT/results/stamp_kmeans_matrix}
TIMEOUT=${TIMEOUT:-12m}
WORKLOADS=${WORKLOADS:-"low high"}
CORES=${CORES:-"4 8 16"}
MODES=${MODES:-"basic fifo timestamp"}
FIXED_ITERATIONS=${FIXED_ITERATIONS:-0}
if [[ ! $FIXED_ITERATIONS =~ ^[0-9]+$ ]]; then
  echo "FIXED_ITERATIONS must be a non-negative integer" >&2
  exit 2
fi
CONFIG=$GEM5_ROOT/configs/deprecated/example/se.py
APP=$STAMP_ROOT/kmeans/kmeans
INPUT=$STAMP_ROOT/kmeans/inputs/random-n2048-d16-c16.txt
mkdir -p "$OUT_ROOT"
for workload in $WORKLOADS; do
  if [[ $workload == low ]]; then params="-m40 -n40 -t0.05"; else params="-m15 -n15 -t0.05"; fi
  if (( FIXED_ITERATIONS > 0 )); then
    params="$params -r$FIXED_ITERATIONS"
  fi
  for cores in $CORES; do
    for mode in $MODES; do
      out="$OUT_ROOT/${workload}_${mode}_p${cores}"
      if [[ -f $out/exit.status ]] && [[ $(<"$out/exit.status") == 0 ]]; then continue; fi
      mkdir -p "$out"
      extra=()
      case $mode in
        basic) bin=$GEM5_ROOT/build/X86_TCC/gem5.opt ;;
        fifo) bin=$GEM5_ROOT/build/X86_TCC_OPT/gem5.opt ;;
        timestamp) bin=$GEM5_ROOT/build/X86_TCC/gem5.opt; extra+=(--tcc-timestamp-commit-arbiter) ;;
      esac
      echo "START workload=$workload mode=$mode cores=$cores fixed_iterations=$FIXED_ITERATIONS"
      printf '%q ' "$bin" -d "$out" "$CONFIG" --ruby \
        --cpu-type=TimingSimpleCPU --num-cpus="$cores" --cmd="$APP" \
        --options="$params -i $INPUT -p$cores" "${extra[@]}" \
        >"$out/command.txt"
      set +e
      /usr/bin/time -p timeout "$TIMEOUT" "$bin" -d "$out" "$CONFIG" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cores" --cmd="$APP" \
        --options="$params -i $INPUT -p$cores" "${extra[@]}" >"$out/console.log" 2>&1
      status=$?
      set -e
      echo "$status" >"$out/exit.status"
      echo "END workload=$workload mode=$mode cores=$cores status=$status"
    done
  done
done
"$GEM5_ROOT/util/tcc_experiments/stamp/summarize_kmeans_matrix.sh" "$OUT_ROOT" || true

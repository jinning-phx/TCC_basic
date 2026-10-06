#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-$(cd "$(dirname "$0")/../../.." && pwd)}
STAMP_ROOT=${STAMP_ROOT:?set STAMP_ROOT to the patched STAMP root}
OUT_ROOT=${OUT_ROOT:-$GEM5_ROOT/results/stamp_ssca2_matrix}
TIMEOUT=${TIMEOUT:-20m}
CORES=${CORES:-"4 8 16"}
MODES=${MODES:-"basic fifo timestamp"}
SCALE=${SCALE:-13}
SEED=${SEED:-0}

if [[ ! $SCALE =~ ^[0-9]+$ ]] || (( SCALE < 13 )); then
  echo "SCALE must be an integer >= 13; smaller inputs are not valid for this STAMP tree" >&2
  exit 2
fi
if [[ ! $SEED =~ ^[0-9]+$ ]]; then
  echo "SEED must be a non-negative integer" >&2
  exit 2
fi

CONFIG=$GEM5_ROOT/configs/deprecated/example/se.py
APP=$STAMP_ROOT/ssca2/ssca2
mkdir -p "$OUT_ROOT"

failed=0
for cores in $CORES; do
  for mode in $MODES; do
    suffix="${mode}_p${cores}_s${SCALE}"
    if (( SEED != 0 )); then
      suffix="${suffix}_seed${SEED}"
    fi
    out="$OUT_ROOT/$suffix"
    if [[ -f $out/exit.status ]] && [[ $(<"$out/exit.status") == 0 ]] &&
       [[ -f $out/validation.status ]] && [[ $(<"$out/validation.status") == PASS ]]; then
      continue
    fi

    mkdir -p "$out"
    extra=()
    case $mode in
      basic) bin=$GEM5_ROOT/build/X86_TCC/gem5.opt ;;
      fifo) bin=$GEM5_ROOT/build/X86_TCC_OPT/gem5.opt ;;
      timestamp)
        bin=$GEM5_ROOT/build/X86_TCC/gem5.opt
        extra+=(--tcc-timestamp-commit-arbiter)
        ;;
      *) echo "unsupported mode: $mode" >&2; exit 2 ;;
    esac

    params="-s${SCALE} -r${SEED} -i1.0 -u1.0 -l3 -p3 -t${cores}"
    echo "START benchmark=ssca2 mode=$mode cores=$cores scale=$SCALE seed=$SEED"
    printf '%q ' "$bin" -d "$out" "$CONFIG" --ruby \
      --cpu-type=TimingSimpleCPU --num-cpus="$cores" --cmd="$APP" \
      --options="$params" "${extra[@]}" >"$out/command.txt"

    set +e
    /usr/bin/time -p timeout "$TIMEOUT" "$bin" -d "$out" "$CONFIG" \
      --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cores" --cmd="$APP" \
      --options="$params" "${extra[@]}" >"$out/console.log" 2>&1
    simulator_status=$?
    set -e
    echo "$simulator_status" >"$out/simulator.exit.status"

    commits=0
    if [[ -f $out/stats.txt ]]; then
      commits=$(awk '$1~/m_tm_commits$/{v+=$2} END{printf "%.0f",v+0}' "$out/stats.txt")
    fi

    validation=FAIL
    if (( simulator_status == 0 )) && (( commits > 0 )) &&
       grep -q 'computeGraph() completed execution.' "$out/console.log" &&
       grep -q 'Time taken for all is' "$out/console.log" &&
       ! grep -Eq 'Assertion|fatal:|panic:|core dumped' "$out/console.log"; then
      validation=PASS
    fi
    echo "$validation" >"$out/validation.status"

    if [[ $validation == PASS ]]; then
      echo 0 >"$out/exit.status"
    else
      echo 1 >"$out/exit.status"
      failed=1
    fi
    echo "END benchmark=ssca2 mode=$mode cores=$cores seed=$SEED simulator_status=$simulator_status validation=$validation commits=$commits"
  done
done

SCALES=$SCALE SEEDS=$SEED CORES=$CORES MODES=$MODES \
  "$GEM5_ROOT/util/tcc_experiments/stamp/summarize_ssca2_matrix.sh" \
  "$OUT_ROOT" || true
exit "$failed"

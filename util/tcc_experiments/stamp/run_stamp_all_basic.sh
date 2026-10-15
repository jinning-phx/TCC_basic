#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-$(cd "$(dirname "$0")/../../.." && pwd)}
STAMP_ROOT=${STAMP_ROOT:?set STAMP_ROOT to the patched STAMP root}
OUT_ROOT=${OUT_ROOT:-$GEM5_ROOT/results/stamp_all_basic}
INPUT_ROOT=$GEM5_ROOT/results/stamp_inputs
GEM5_BIN=${GEM5_BIN:-$GEM5_ROOT/build/X86_TCC/gem5.opt}
CONFIG=${CONFIG:-$GEM5_ROOT/configs/deprecated/example/se.py}
CORES=${CORES:-"2 4 8 16"}
BENCHMARKS=${BENCHMARKS:-"bayes genome intruder kmeans labyrinth ssca2 vacation yada"}
TIMEOUT=${TIMEOUT:-10m}
BACKOFF_BASE=${BACKOFF_BASE:-8}
BACKOFF_MAX=${BACKOFF_MAX:-512}
BACKOFF_SKEW=${BACKOFF_SKEW:-7}
INTRUDER_ATTACK_PERCENT=${INTRUDER_ATTACK_PERCENT:-50}
INTRUDER_FLOWS=${INTRUDER_FLOWS:-8}
BAYES_VARIABLES=${BAYES_VARIABLES:-4}
BAYES_RECORDS=${BAYES_RECORDS:-16}
VACATION_RELATIONS=${VACATION_RELATIONS:-256}
VACATION_TRANSACTIONS=${VACATION_TRANSACTIONS:-64}
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-/home/bxcui/miniconda3/lib}

if [[ -n $GEM5_PYTHON_LIB ]]; then
  export LD_LIBRARY_PATH="$GEM5_PYTHON_LIB:${LD_LIBRARY_PATH:-}"
fi

mkdir -p "$OUT_ROOT" "$INPUT_ROOT"
printf 'benchmark\tcores\tvalidation\toracle\tsimulator_status\tsimTicks\tcommits\taborts\tabort_rate\tmax_commit_wait_cycles\tcommit_data_wait_cycles\tcommit_publish_wait_cycles\tcommit_release_wait_cycles\tnetwork_waits\ttimestamp_order_waits\n' > "$OUT_ROOT/summary.tsv"

prepare_kmeans_input() {
  local dst="$INPUT_ROOT/kmeans"
  mkdir -p "$dst"
  if [[ ! -f $dst/color100 ]]; then
    gzip -dc "$STAMP_ROOT/kmeans/inputs/color100.gz" > "$dst/color100"
  fi
  printf '%s' "results/stamp_inputs/kmeans/color100"
}

prepare_labyrinth_input() {
  local dst="$INPUT_ROOT/labyrinth"
  mkdir -p "$dst"
  if [[ ! -f $dst/tiny-8x8x2-n4.txt ]]; then
    printf '%s\n' \
      '# Deterministic four-path correctness input' \
      'd 8 8 2' \
      'p 0 0 0 7 7 0' \
      'p 0 7 0 7 1 0' \
      'p 1 0 1 6 7 1' \
      'p 1 7 1 6 2 1' > "$dst/tiny-8x8x2-n4.txt"
  fi
  printf '%s' "results/stamp_inputs/labyrinth/tiny-8x8x2-n4.txt"
}

prepare_yada_input() {
  local dst="$INPUT_ROOT/yada"
  mkdir -p "$dst"
  for suffix in ele node poly; do
    if [[ ! -f $dst/spiral.2.$suffix ]]; then
      gzip -dc "$STAMP_ROOT/yada/inputs/spiral.2.$suffix.gz" > "$dst/spiral.2.$suffix"
    fi
  done
  printf '%s' "results/stamp_inputs/yada/spiral.2"
}

params_for() {
  local app=$1 cores=$2
  case $app in
    bayes) printf '%s' "-v$BAYES_VARIABLES -r$BAYES_RECORDS -n2 -p20 -s1 -i2 -e2 -t$cores" ;;
    genome) printf '%s' "-g64 -s8 -n64 -t$cores" ;;
    intruder) printf '%s' "-a$INTRUDER_ATTACK_PERCENT -l4 -n$INTRUDER_FLOWS -s1 -t$cores" ;;
    kmeans) printf '%s' "-m4 -n4 -t0.05 -r1 -i $(prepare_kmeans_input) -p$cores" ;;
    labyrinth) printf '%s' "-i $(prepare_labyrinth_input) -t$cores" ;;
    ssca2) printf '%s' "-s13 -r0 -i1.0 -u1.0 -l3 -p3 -t$cores" ;;
    vacation) printf '%s' "-n2 -q90 -u98 -r$VACATION_RELATIONS -t$VACATION_TRANSACTIONS -c$cores" ;;
    yada) printf '%s' "-a20 -i $(prepare_yada_input) -t$cores" ;;
    *) echo "unsupported benchmark: $app" >&2; return 2 ;;
  esac
}

marker_ok() {
  local app=$1 log=$2
  case $app in
    bayes) grep -qx 'TCC_ORACLE bayes acyclic=1' "$log" ;;
    genome) grep -qx 'TCC_ORACLE genome match=1' "$log" ;;
    intruder)
      awk '$1=="TCC_ORACLE" && $2=="intruder" {
             split($3, found, "="); split($4, attacks, "=");
             if (found[2] == attacks[2] && found[2] + 0 > 0) ok=1
           } END {exit !ok}' "$log"
      ;;
    kmeans)
      grep -Eq '^TCC_ORACLE kmeans valid=1 assignments=[0-9a-f]{16} objects=[0-9]+ clusters=[0-9]+ invalid_assignments=0 nonfinite_centers=0$' "$log"
      ;;
    labyrinth) grep -qx 'TCC_ORACLE labyrinth paths=valid' "$log" ;;
    ssca2)
      grep -Eq '^TCC_ORACLE ssca2 valid=1 graph=[0-9a-f]{16} vertices=[0-9]+ directed=[0-9]+ undirected=[0-9]+$' "$log"
      ;;
    vacation) grep -qx 'TCC_ORACLE vacation tables=valid' "$log" ;;
    yada) grep -qx 'TCC_ORACLE yada mesh=valid' "$log" ;;
  esac
}

oracle_value() {
  local log=$1
  local value
  value=$(grep '^TCC_ORACLE ' "$log" | tail -n 1 | sed -E 's/[[:space:]]+/_/g' || true)
  printf '%s' "${value:-NA}"
}

sum_stat() {
  local file=$1 suffix=$2
  awk -v suffix="$suffix" '$1 ~ suffix "$" {v += $2} END {printf "%.0f", v+0}' "$file"
}

max_stat() {
  local file=$1 suffix=$2
  awk -v suffix="$suffix" '$1 ~ suffix "$" && $2 > v {v=$2} END {printf "%.0f", v+0}' "$file"
}

failed=0
for app in $BENCHMARKS; do
  binary="$STAMP_ROOT/$app/$app"
  [[ -x $binary ]] || { echo "missing executable: $binary" >&2; exit 2; }

  for cores in $CORES; do
    out="$OUT_ROOT/${app}_basic_p${cores}"
    mkdir -p "$out"
    params=$(params_for "$app" "$cores")

    if [[ -f $out/validation.status ]] && [[ $(<"$out/validation.status") == PASS ]]; then
      echo "SKIP benchmark=$app cores=$cores validation=PASS"
    else
      printf 'cd %q && ' "$GEM5_ROOT" > "$out/command.txt"
      printf '%q ' "$GEM5_BIN" -d "$out" "$CONFIG" --ruby \
        --cpu-type=TimingSimpleCPU --num-cpus="$cores" \
        --tcc-strict-commit-boundary --tcc-conflict-backoff-base-cycles="$BACKOFF_BASE" --tcc-conflict-backoff-max-cycles="$BACKOFF_MAX" --tcc-conflict-backoff-core-skew-cycles="$BACKOFF_SKEW" --cmd="$binary" --options="$params" \
        >> "$out/command.txt"
      printf '\n' >> "$out/command.txt"

      echo "START benchmark=$app mode=basic-strict cores=$cores"
      set +e
      (cd "$GEM5_ROOT" &&
        /usr/bin/time -p timeout "$TIMEOUT" "$GEM5_BIN" -d "$out" "$CONFIG" \
          --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cores" \
          --tcc-strict-commit-boundary --tcc-conflict-backoff-base-cycles="$BACKOFF_BASE" --tcc-conflict-backoff-max-cycles="$BACKOFF_MAX" --tcc-conflict-backoff-core-skew-cycles="$BACKOFF_SKEW" --cmd="$binary" --options="$params") \
          > "$out/console.log" 2>&1
      simulator_status=$?
      set -e
      echo "$simulator_status" > "$out/simulator.exit.status"

      commits=0
      [[ -s $out/stats.txt ]] && commits=$(sum_stat "$out/stats.txt" m_tm_commits)
      validation=FAIL
      if (( simulator_status == 0 && commits > 0 )) &&
         marker_ok "$app" "$out/console.log" &&
         ! grep -Eq '([Aa]ssertion.*failed|fatal:|panic:|core dumped|INVALID!|TCC_ORACLE .*valid=0|TCC_ORACLE yada mesh=invalid)' "$out/console.log"; then
        validation=PASS
      fi
      echo "$validation" > "$out/validation.status"
      [[ $validation == PASS ]] || failed=1
      echo "END benchmark=$app cores=$cores simulator_status=$simulator_status validation=$validation commits=$commits"
    fi

    simulator_status=$(<"$out/simulator.exit.status")
    validation=$(<"$out/validation.status")
    oracle=$(oracle_value "$out/console.log")
    stats="$out/stats.txt"
    if [[ -s $stats ]]; then
      sim_ticks=$(awk '$1=="simTicks"{printf "%.0f",$2; exit}' "$stats")
      commits=$(sum_stat "$stats" m_tm_commits)
      aborts=$(sum_stat "$stats" m_tm_aborts)
      max_wait=$(max_stat "$stats" m_tm_max_commit_wait_cycles)
      data_wait=$(sum_stat "$stats" m_tcc_commit_data_wait_cycles)
      publish_wait=$(sum_stat "$stats" m_tcc_commit_publish_wait_cycles)
      release_wait=$(sum_stat "$stats" m_tcc_commit_release_wait_cycles)
      network_waits=$(sum_stat "$stats" m_tcc_network_waits)
      timestamp_waits=$(sum_stat "$stats" m_tcc_timestamp_order_waits)
      abort_rate=$(awk -v a="$aborts" -v c="$commits" 'BEGIN {if(a+c==0) printf "0.000000"; else printf "%.6f", a/(a+c)}')
    else
      sim_ticks=NA commits=NA aborts=NA abort_rate=NA max_wait=NA
      data_wait=NA publish_wait=NA release_wait=NA network_waits=NA timestamp_waits=NA
    fi
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$app" "$cores" "$validation" "$oracle" "$simulator_status" "$sim_ticks" \
      "$commits" "$aborts" "$abort_rate" "$max_wait" "$data_wait" \
      "$publish_wait" "$release_wait" "$network_waits" "$timestamp_waits" \
      >> "$OUT_ROOT/summary.tsv"
  done
done

{
  echo "# STAMP all-benchmark Basic TCC validation"
  echo "- Conflict abort: eager (default correctness mode)"
  echo "- Retry backoff: base=$BACKOFF_BASE max=$BACKOFF_MAX skew=$BACKOFF_SKEW"
  echo "- Intruder bounded input: attacks=$INTRUDER_ATTACK_PERCENT% flows=$INTRUDER_FLOWS"
  echo "- Bayes bounded input: variables=$BAYES_VARIABLES records=$BAYES_RECORDS"
  echo "- Vacation bounded input: relations=$VACATION_RELATIONS transactions=$VACATION_TRANSACTIONS"
  echo
  echo "- Arbiter: Basic global commit token"
  echo "- Commit boundary: strict"
  echo "- CPU: TimingSimpleCPU"
  echo "- Ruby: enabled"
  echo "- Guest cwd: $GEM5_ROOT"
  echo "- gem5 commit: $(git -C "$GEM5_ROOT" rev-parse HEAD)"
  echo "- Stable input root: $INPUT_ROOT (guest argv uses results/stamp_inputs/...)"
  echo "- Benchmarks: $BENCHMARKS"
  echo "- Cores: $CORES"
  echo "- Overall: $([[ $failed == 0 ]] && echo PASS || echo FAIL)"
  echo
  echo 'Every PASS requires an application-specific TCC_ORACLE. Yada runs the real mesh_check; Kmeans validates every assignment and finite center and emits an assignment hash; SSCA2 validates graph prefix indexes and endpoint ranges and emits a graph hash.'
} > "$OUT_ROOT/README.md"

exit "$failed"

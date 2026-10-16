#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-$(cd "$(dirname "$0")/../../.." && pwd)}
STAMP_ROOT=${STAMP_ROOT:?set STAMP_ROOT to the patched STAMP root}
OUT_ROOT=${OUT_ROOT:-$GEM5_ROOT/results/stamp_all_basic}
INPUT_ROOT=$GEM5_ROOT/results/stamp_inputs
CONFIG=${CONFIG:-$GEM5_ROOT/configs/deprecated/example/se.py}
CORES=${CORES:-"2 4 8 16"}
BENCHMARKS=${BENCHMARKS:-"bayes genome intruder kmeans labyrinth ssca2 vacation yada"}
MODE=${MODE:-basic}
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
SSCA2_SCALE=${SSCA2_SCALE:-13}
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-/home/bxcui/miniconda3/lib}
EXTRA_GEM5_ARGS=${EXTRA_GEM5_ARGS:-}

mode_args=()
extra_gem5_args=()
if [[ -n $EXTRA_GEM5_ARGS ]]; then
  read -r -a extra_gem5_args <<< "$EXTRA_GEM5_ARGS"
fi
case $MODE in
  basic)
    GEM5_BIN=${GEM5_BIN:-$GEM5_ROOT/build/X86_TCC/gem5.opt}
    ;;
  fifo)
    GEM5_BIN=${GEM5_BIN:-$GEM5_ROOT/build/X86_TCC_OPT/gem5.opt}
    ;;
  timestamp)
    GEM5_BIN=${GEM5_BIN:-$GEM5_ROOT/build/X86_TCC/gem5.opt}
    mode_args+=(--tcc-timestamp-commit-arbiter)
    ;;
  *)
    echo "unsupported MODE: $MODE (expected basic, fifo, or timestamp)" >&2
    exit 2
    ;;
esac

if [[ -n $GEM5_PYTHON_LIB ]]; then
  export LD_LIBRARY_PATH="$GEM5_PYTHON_LIB:${LD_LIBRARY_PATH:-}"
fi

mkdir -p "$OUT_ROOT" "$INPUT_ROOT"
printf 'benchmark\tmode\tcores\tvalidation\toracle\tsimulator_status\tsimTicks\tcommits\taborts\tabort_rate\tcommit_wait_cycles\tcommit_wait_transactions\tavg_commit_wait_cycles\tp95_commit_wait_upper\tp99_commit_wait_upper\tmax_commit_wait_cycles\tcommit_data_wait_cycles\tmax_commit_data_wait_cycles\tcommit_publish_wait_cycles\tmax_commit_publish_wait_cycles\tcommit_release_wait_cycles\tmax_commit_release_wait_cycles\tnetwork_waits\ttimestamp_order_waits\ttimestamp_wait_cycles\ttimestamp_wait_transactions\ttimestamp_max_wait_cycles\ttoken_blocker_observations\ttoken_blocker_switches\tunknown_token_blocker_observations\ttoken_blocker_wait_cycles\tmax_token_blocker_wait_cycles\tconflict_recovery_samples\tconflict_recovery_max_cycles\tfifo_enqueues\tfifo_grants\tfifo_cancellations\tfifo_same_tick_reorders\tfifo_requests_ahead\tfifo_max_requests_ahead\tfifo_queue_wait_cycles\tfifo_max_queue_wait_cycles\ttoken_hold_cycles\ttoken_hold_transactions\tavg_token_hold_cycles\tmax_token_hold_cycles\tfifo_release_to_grant_cycles\tfifo_release_to_grant_samples\tfifo_max_release_to_grant_cycles\tcommit_install_wait_cycles\tcommit_install_wait_transactions\tmax_commit_install_wait_cycles\tcommit_l1_publish_wait_cycles\tcommit_l1_publish_wait_transactions\tmax_commit_l1_publish_wait_cycles\tmax_commit_install_acks_per_transaction\tmax_commit_publish_acks_per_transaction\tpublish_install_tail_transactions\tpublish_l1_tail_transactions\tpublish_tied_tail_transactions\n' > "$OUT_ROOT/summary.tsv"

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
    ssca2) printf '%s' "-s$SSCA2_SCALE -r0 -i1.0 -u1.0 -l3 -p3 -t$cores" ;;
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

hist_percentile_upper() {
  local file=$1 suffix=$2 percentile=$3
  awk -v suffix="$suffix" '
    $1 ~ suffix "::[0-9]+-[0-9]+$" {
      name=$1
      sub(/^.*::/, "", name)
      split(name, bounds, "-")
      key=bounds[1] SUBSEP bounds[2]
      count[key]+=$2
    }
    END {
      for (key in count) {
        split(key, bounds, SUBSEP)
        print bounds[1], bounds[2], count[key]
      }
    }
  ' "$file" | sort -n -k1,1 | awk -v percentile="$percentile" '
    { low[n]=$1; high[n]=$2; count[n]=$3; total+=$3; n++ }
    END {
      if (!total) { print "NA"; exit }
      target=total*percentile
      for (i=0; i<n; i++) {
        cumulative+=count[i]
        if (cumulative >= target) { print high[i]; exit }
      }
      print high[n-1]
    }
  '
}

failed=0
for app in $BENCHMARKS; do
  binary="$STAMP_ROOT/$app/$app"
  [[ -x $binary ]] || { echo "missing executable: $binary" >&2; exit 2; }

  for cores in $CORES; do
    out="$OUT_ROOT/${app}_${MODE}_p${cores}"
    mkdir -p "$out"
    params=$(params_for "$app" "$cores")

    if [[ -f $out/validation.status ]] && [[ $(<"$out/validation.status") == PASS ]]; then
      echo "SKIP benchmark=$app cores=$cores validation=PASS"
    else
      printf 'cd %q && ' "$GEM5_ROOT" > "$out/command.txt"
      printf '%q ' "$GEM5_BIN" -d "$out" "$CONFIG" --ruby \
        --cpu-type=TimingSimpleCPU --num-cpus="$cores" \
        --tcc-strict-commit-boundary --tcc-conflict-backoff-base-cycles="$BACKOFF_BASE" --tcc-conflict-backoff-max-cycles="$BACKOFF_MAX" --tcc-conflict-backoff-core-skew-cycles="$BACKOFF_SKEW" "${mode_args[@]}" "${extra_gem5_args[@]}" --cmd="$binary" --options="$params" \
        >> "$out/command.txt"
      printf '\n' >> "$out/command.txt"

      echo "START benchmark=$app mode=$MODE-strict cores=$cores"
      set +e
      (cd "$GEM5_ROOT" &&
        /usr/bin/time -p timeout "$TIMEOUT" "$GEM5_BIN" -d "$out" "$CONFIG" \
          --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cores" \
          --tcc-strict-commit-boundary --tcc-conflict-backoff-base-cycles="$BACKOFF_BASE" --tcc-conflict-backoff-max-cycles="$BACKOFF_MAX" --tcc-conflict-backoff-core-skew-cycles="$BACKOFF_SKEW" "${mode_args[@]}" "${extra_gem5_args[@]}" --cmd="$binary" --options="$params") \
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
      commit_wait=$(sum_stat "$stats" m_tm_commit_wait_cycles)
      commit_wait_transactions=$(sum_stat "$stats" m_tm_commit_wait_transactions)
      avg_commit_wait=$(awk -v w="$commit_wait" -v n="$commit_wait_transactions" 'BEGIN {if(n==0) print "0.000"; else printf "%.3f", w/n}')
      p95_commit_wait=$(hist_percentile_upper "$stats" m_tm_commit_wait_distribution 0.95)
      p99_commit_wait=$(hist_percentile_upper "$stats" m_tm_commit_wait_distribution 0.99)
      max_wait=$(max_stat "$stats" m_tm_max_commit_wait_cycles)
      data_wait=$(sum_stat "$stats" m_tcc_commit_data_wait_cycles)
      max_data_wait=$(max_stat "$stats" m_tcc_max_commit_data_wait_cycles)
      publish_wait=$(sum_stat "$stats" m_tcc_commit_publish_wait_cycles)
      max_publish_wait=$(max_stat "$stats" m_tcc_max_commit_publish_wait_cycles)
      release_wait=$(sum_stat "$stats" m_tcc_commit_release_wait_cycles)
      max_release_wait=$(max_stat "$stats" m_tcc_max_commit_release_wait_cycles)
      network_waits=$(sum_stat "$stats" m_tcc_network_waits)
      timestamp_waits=$(sum_stat "$stats" m_tcc_timestamp_order_waits)
      timestamp_wait_cycles=$(sum_stat "$stats" m_tcc_timestamp_wait_cycles)
      timestamp_wait_transactions=$(sum_stat "$stats" m_tcc_timestamp_wait_transactions)
      timestamp_max_wait=$(max_stat "$stats" m_tcc_timestamp_max_wait_cycles)
      token_blocker_observations=$(sum_stat "$stats" m_tcc_token_blocker_observations)
      token_blocker_switches=$(sum_stat "$stats" m_tcc_token_blocker_switches)
      unknown_token_blockers=$(sum_stat "$stats" m_tcc_unknown_token_blocker_observations)
      token_blocker_wait=$(sum_stat "$stats" m_tcc_token_blocker_wait_cycles)
      max_token_blocker_wait=$(max_stat "$stats" m_tcc_max_token_blocker_wait_cycles)
      conflict_recovery_samples=$(sum_stat "$stats" 'm_tcc_conflict_recovery_cycles::samples')
      conflict_recovery_max=$(max_stat "$stats" 'm_tcc_conflict_recovery_cycles::max_value')
      fifo_enqueues=$(sum_stat "$stats" m_tcc_fifo_enqueues)
      fifo_grants=$(sum_stat "$stats" m_tcc_fifo_grants)
      fifo_cancellations=$(sum_stat "$stats" m_tcc_fifo_cancellations)
      fifo_same_tick_reorders=$(sum_stat "$stats" m_tcc_fifo_same_tick_reorders)
      fifo_requests_ahead=$(sum_stat "$stats" m_tcc_fifo_requests_ahead)
      fifo_max_requests_ahead=$(max_stat "$stats" m_tcc_fifo_max_requests_ahead)
      fifo_queue_wait=$(sum_stat "$stats" m_tcc_fifo_queue_wait_cycles)
      fifo_max_queue_wait=$(max_stat "$stats" m_tcc_fifo_max_queue_wait_cycles)
      token_hold=$(sum_stat "$stats" m_tcc_token_hold_cycles)
      token_hold_transactions=$(sum_stat "$stats" m_tcc_token_hold_transactions)
      avg_token_hold=$(awk -v h="$token_hold" -v n="$token_hold_transactions" 'BEGIN {if(n==0) print "0.000"; else printf "%.3f", h/n}')
      max_token_hold=$(max_stat "$stats" m_tcc_max_token_hold_cycles)
      fifo_release_to_grant=$(sum_stat "$stats" m_tcc_fifo_release_to_grant_cycles)
      fifo_release_to_grant_samples=$(sum_stat "$stats" m_tcc_fifo_release_to_grant_samples)
      fifo_max_release_to_grant=$(max_stat "$stats" m_tcc_fifo_max_release_to_grant_cycles)
      commit_install_wait=$(sum_stat "$stats" m_tcc_commit_install_wait_cycles)
      commit_install_wait_transactions=$(sum_stat "$stats" m_tcc_commit_install_wait_transactions)
      max_commit_install_wait=$(max_stat "$stats" m_tcc_max_commit_install_wait_cycles)
      commit_l1_publish_wait=$(sum_stat "$stats" m_tcc_commit_l1_publish_wait_cycles)
      commit_l1_publish_wait_transactions=$(sum_stat "$stats" m_tcc_commit_l1_publish_wait_transactions)
      max_commit_l1_publish_wait=$(max_stat "$stats" m_tcc_max_commit_l1_publish_wait_cycles)
      max_commit_install_acks=$(max_stat "$stats" m_tcc_max_commit_install_acks_per_transaction)
      max_commit_publish_acks=$(max_stat "$stats" m_tcc_max_commit_publish_acks_per_transaction)
      publish_install_tail=$(sum_stat "$stats" m_tcc_publish_install_tail_transactions)
      publish_l1_tail=$(sum_stat "$stats" m_tcc_publish_l1_tail_transactions)
      publish_tied_tail=$(sum_stat "$stats" m_tcc_publish_tied_tail_transactions)
      abort_rate=$(awk -v a="$aborts" -v c="$commits" 'BEGIN {if(a+c==0) printf "0.000000"; else printf "%.6f", a/(a+c)}')
    else
      sim_ticks=NA commits=NA aborts=NA abort_rate=NA commit_wait=NA
      commit_wait_transactions=NA avg_commit_wait=NA p95_commit_wait=NA
      p99_commit_wait=NA max_wait=NA data_wait=NA max_data_wait=NA
      publish_wait=NA max_publish_wait=NA release_wait=NA max_release_wait=NA
      network_waits=NA timestamp_waits=NA timestamp_wait_cycles=NA
      timestamp_wait_transactions=NA timestamp_max_wait=NA
      token_blocker_observations=NA token_blocker_switches=NA
      unknown_token_blockers=NA token_blocker_wait=NA max_token_blocker_wait=NA
      conflict_recovery_samples=NA conflict_recovery_max=NA
      fifo_enqueues=NA fifo_grants=NA fifo_cancellations=NA
      fifo_same_tick_reorders=NA fifo_requests_ahead=NA fifo_max_requests_ahead=NA
      fifo_queue_wait=NA fifo_max_queue_wait=NA token_hold=NA
      token_hold_transactions=NA avg_token_hold=NA max_token_hold=NA
      fifo_release_to_grant=NA fifo_release_to_grant_samples=NA
      fifo_max_release_to_grant=NA
      commit_install_wait=NA commit_install_wait_transactions=NA
      max_commit_install_wait=NA commit_l1_publish_wait=NA
      commit_l1_publish_wait_transactions=NA max_commit_l1_publish_wait=NA
      max_commit_install_acks=NA max_commit_publish_acks=NA
      publish_install_tail=NA publish_l1_tail=NA publish_tied_tail=NA
    fi
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$app" "$MODE" "$cores" "$validation" "$oracle" "$simulator_status" "$sim_ticks" \
      "$commits" "$aborts" "$abort_rate" "$commit_wait" "$commit_wait_transactions" \
      "$avg_commit_wait" "$p95_commit_wait" "$p99_commit_wait" "$max_wait" \
      "$data_wait" "$max_data_wait" "$publish_wait" "$max_publish_wait" \
      "$release_wait" "$max_release_wait" "$network_waits" "$timestamp_waits" \
      "$timestamp_wait_cycles" "$timestamp_wait_transactions" "$timestamp_max_wait" \
      "$token_blocker_observations" "$token_blocker_switches" \
      "$unknown_token_blockers" "$token_blocker_wait" "$max_token_blocker_wait" \
      "$conflict_recovery_samples" "$conflict_recovery_max" "$fifo_enqueues" \
      "$fifo_grants" "$fifo_cancellations" "$fifo_same_tick_reorders" \
      "$fifo_requests_ahead" "$fifo_max_requests_ahead" "$fifo_queue_wait" \
      "$fifo_max_queue_wait" "$token_hold" "$token_hold_transactions" \
      "$avg_token_hold" "$max_token_hold" "$fifo_release_to_grant" \
      "$fifo_release_to_grant_samples" "$fifo_max_release_to_grant" \
      "$commit_install_wait" "$commit_install_wait_transactions" \
      "$max_commit_install_wait" "$commit_l1_publish_wait" \
      "$commit_l1_publish_wait_transactions" "$max_commit_l1_publish_wait" \
      "$max_commit_install_acks" "$max_commit_publish_acks" \
      "$publish_install_tail" "$publish_l1_tail" "$publish_tied_tail" \
      >> "$OUT_ROOT/summary.tsv"
  done
done

{
  echo "# STAMP application-oracle TCC validation"
  echo "- Arbiter: $MODE"
  echo "- Conflict abort: eager (default correctness mode)"
  echo "- Retry backoff: base=$BACKOFF_BASE max=$BACKOFF_MAX skew=$BACKOFF_SKEW"
  echo "- Intruder bounded input: attacks=$INTRUDER_ATTACK_PERCENT% flows=$INTRUDER_FLOWS"
  echo "- Bayes bounded input: variables=$BAYES_VARIABLES records=$BAYES_RECORDS"
  echo "- Vacation bounded input: relations=$VACATION_RELATIONS transactions=$VACATION_TRANSACTIONS"
  echo "- SSCA2 bounded input: scale=$SSCA2_SCALE"
  echo
  echo "- Commit boundary: strict"
  echo "- CPU: TimingSimpleCPU"
  echo "- Ruby: enabled"
  echo "- Guest cwd: $GEM5_ROOT"
  echo "- gem5 commit: $(git -C "$GEM5_ROOT" rev-parse HEAD)"
  echo "- gem5 binary: $GEM5_BIN"
  echo "- Stable input root: $INPUT_ROOT (guest argv uses results/stamp_inputs/...)"
  echo "- Benchmarks: $BENCHMARKS"
  echo "- Cores: $CORES"
  echo "- Overall: $([[ $failed == 0 ]] && echo PASS || echo FAIL)"
  echo
  echo 'Every PASS requires an application-specific TCC_ORACLE. Yada runs the real mesh_check; Kmeans validates every assignment and finite center and emits an assignment hash; SSCA2 validates graph prefix indexes and endpoint ranges and emits a graph hash.'
} > "$OUT_ROOT/README.md"

exit "$failed"

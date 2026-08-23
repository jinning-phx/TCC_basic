#!/usr/bin/env bash
# Compare bounded retry-priority conflict protection on transactional Water.
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/water_retry_priority_20260823}
MOLECULES=${MOLECULES:-64}
STEPS=${STEPS:-3}
CORES=${CORES:-16}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
CASES=${CASES:-"base:0:1:0 pg1_m0:128:1:0 pg1_m1:128:1:1 pg2_m0:128:2:0"}

gem5="$GEM5_ROOT/build/X86_TCC/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
binary="$SPLASH3_ROOT/codes/apps/water-nsquared/WATER-NSQUARED"
mkdir -p "$RESULT_ROOT"
summary="$RESULT_ROOT/summary.tsv"
printf 'case\tmolecules\tsteps\tcores\tmax_priority_cycles\tmin_aborts\tprogress_margin_instructions\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tabort_rate_pct\tconflict_chains\trepeated_aborts\tretries\twait_cycles\tpriority_transactions\tpriority_checks\tpriority_cycles\tpriority_overrides\txtt\thost_seconds\n' > "$summary"

stat_sum() {
    awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for case_spec in $CASES; do
    old_ifs=$IFS; IFS=:; set -- $case_spec; IFS=$old_ifs
    label=$1; bound=$2; min_aborts=$3; progress_margin=$4
    out="$RESULT_ROOT/water_n${MOLECULES}_s${STEPS}_p${CORES}_${label}"
    mkdir -p "$out"
    input="$out/input.txt"
    printf '1.5e-16 %s %s 6\n-1 3000 %s 0\n%s 0.0\n' \
        "$MOLECULES" "$STEPS" "$STEPS" "$CORES" > "$input"
    command=("$gem5" -d "$out" "$config" --ruby
             --cpu-type=TimingSimpleCPU --num-cpus="$CORES"
             --tcc-eager-conflict-abort
             --tcc-conflict-backoff-base-cycles=256
             --tcc-conflict-backoff-max-cycles=2048
             --tcc-conflict-backoff-core-skew-cycles=15
             --tcc-commit-overhead-cycles=1
             --tcc-commit-bytes-per-cycle=64)
    if test "$bound" -ne 0; then
        command+=(--tcc-retry-priority-deferral
                  --tcc-retry-priority-min-aborts="$min_aborts"
                  --tcc-retry-priority-max-cycles="$bound"
                  --tcc-retry-priority-progress-margin-instructions="$progress_margin")
    fi
    command+=(--cmd="$binary" --input="$input")
    printf '%q ' "${command[@]}" > "$out/command.txt"; printf '\n' >> "$out/command.txt"

    previous_dir=$PWD
    cd "$SPLASH3_ROOT/codes/apps/water-nsquared"
    /usr/bin/time -p -o "$out/host_time.txt" timeout "$RUN_TIMEOUT" \
        "${command[@]}" > "$out/console.log" 2>&1
    status=$?
    cd "$previous_dir"
    printf '%s\n' "$status" > "$out/exit_code.txt"
    pass=0
    if test "$status" -eq 0 && grep -q 'Exited Happily with XTT' "$out/console.log" &&
       grep -q 'Exiting @ tick' "$out/console.log" &&
       ! grep -Eq 'fatal:|panic:|ERROR:|Simulated exit code not 0' "$out/console.log"; then
        pass=1
    fi

    stats="$out/stats.txt"
    sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "$stats")
    sim_insts=$(awk '$1 == "simInsts" {print $2; exit}' "$stats")
    commits=$(stat_sum "$stats" m_tm_commits)
    aborts=$(stat_sum "$stats" m_tm_conflict_aborts)
    chains=$(stat_sum "$stats" m_tcc_conflict_progress_recovered_samples)
    repeated=$(stat_sum "$stats" m_tcc_conflict_progress_repeated_aborts)
    retries=$(stat_sum "$stats" m_tcc_commit_retries)
    wait_cycles=$(stat_sum "$stats" m_tm_commit_wait_cycles)
    priority_transactions=$(stat_sum "$stats" m_tcc_retry_priority_deferred_transactions)
    priority_checks=$(stat_sum "$stats" m_tcc_retry_priority_deferral_checks)
    priority_cycles=$(stat_sum "$stats" m_tcc_retry_priority_deferral_cycles)
    priority_overrides=$(stat_sum "$stats" m_tcc_retry_priority_deferral_overrides)
    abort_rate=$(awk -v a="$aborts" -v c="$commits" 'BEGIN {n=a+c; if (n) printf "%.6f", 100*a/n; else print "0"}')
    xtt=$(sed -n 's/.*Exited Happily with XTT = \([^ ]*\).*/\1/p' "$out/console.log" | tail -1)
    host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$label" "$MOLECULES" "$STEPS" "$CORES" "$bound" "$min_aborts" \
        "$progress_margin" "$status" "$pass" "$sim_ticks" "$sim_insts" \
        "$commits" "$aborts" \
        "$abort_rate" "$chains" "$repeated" "$retries" "$wait_cycles" \
        "$priority_transactions" "$priority_checks" "$priority_cycles" \
        "$priority_overrides" "$xtt" "$host_seconds" >> "$summary"
    tail -n 1 "$summary"
done

cat "$summary"

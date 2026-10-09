#!/usr/bin/env bash
# Compare delayed conflict handling, eager abort, backoff, and their combination.
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/water_eager_abort_20260821}
MOLECULES=${MOLECULES:-64}
CORES=${CORES:-16}
STEPS=${STEPS:-3}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
CASES=${CASES:-"delayed:0:0:512:0 eager:1:0:512:0 backoff:0:256:2048:15 eager_backoff:1:256:2048:15"}

gem5="$GEM5_ROOT/build/X86_TCC/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
binary="$SPLASH3_ROOT/codes/apps/water-nsquared/WATER-NSQUARED"
mkdir -p "$RESULT_ROOT"
summary="$RESULT_ROOT/summary.tsv"
printf 'case\tmolecules\tsteps\tcores\teager\tbase_cycles\tmax_cycles\tskew_cycles\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tabort_rate_pct\teager_aborts\tretries\twait_cycles\tbackoff_events\tbackoff_cycles\tmax_consecutive\tpacket_bytes\txtt\thost_seconds\n' > "$summary"

stat_sum() {
    awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for case_spec in $CASES; do
    old_ifs=$IFS; IFS=:; set -- $case_spec; IFS=$old_ifs
    label=$1; eager=$2; base=$3; max=$4; skew=$5
    out="$RESULT_ROOT/water_n${MOLECULES}_s${STEPS}_p${CORES}_${label}"
    mkdir -p "$out"
    input="$out/input.txt"
    printf '1.5e-16 %s %s 6\n-1 3000 %s 0\n%s 0.0\n' \
        "$MOLECULES" "$STEPS" "$STEPS" "$CORES" > "$input"
    command=("$gem5" -d "$out" "$config" --ruby
             --cpu-type=TimingSimpleCPU --num-cpus="$CORES"
             --tcc-conflict-backoff-base-cycles="$base"
             --tcc-conflict-backoff-max-cycles="$max"
             --tcc-conflict-backoff-core-skew-cycles="$skew")
    if test "$eager" -eq 1; then
        command+=(--tcc-eager-conflict-abort)
    else
        command+=(--tcc-deferred-conflict-abort)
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
    if test "$status" -eq 0 &&
       grep -q 'Exited Happily with XTT' "$out/console.log" &&
       grep -q 'Exiting @ tick' "$out/console.log" &&
       ! grep -Eq 'fatal:|panic:|ERROR:|Simulated exit code not 0' "$out/console.log"; then
        pass=1
    fi

    stats="$out/stats.txt"
    sim_ticks=0; sim_insts=0; commits=0; aborts=0; eager_aborts=0
    retries=0; wait_cycles=0; backoff_events=0; backoff_cycles=0
    max_consecutive=0; packet_bytes=0
    if test -s "$stats"; then
        sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "$stats")
        sim_insts=$(awk '$1 == "simInsts" {print $2; exit}' "$stats")
        commits=$(stat_sum "$stats" m_tm_commits)
        aborts=$(stat_sum "$stats" m_tm_aborts)
        eager_aborts=$(stat_sum "$stats" m_tcc_eager_conflict_aborts)
        retries=$(stat_sum "$stats" m_tcc_commit_retries)
        wait_cycles=$(stat_sum "$stats" m_tm_commit_wait_cycles)
        backoff_events=$(stat_sum "$stats" m_tcc_conflict_backoff_events)
        backoff_cycles=$(stat_sum "$stats" m_tcc_conflict_backoff_cycles)
        max_consecutive=$(awk '$1 ~ /m_tcc_max_consecutive_conflict_aborts$/ && $2 > max {max=$2} END {print max+0}' "$stats")
        packet_bytes=$(stat_sum "$stats" m_tcc_commit_packet_bytes)
    fi
    abort_rate=$(awk -v a="$aborts" -v c="$commits" 'BEGIN {n=a+c; if (n) printf "%.6f", 100*a/n; else print "0"}')
    xtt=$(sed -n 's/.*Exited Happily with XTT = \([^ ]*\).*/\1/p' "$out/console.log" | tail -1)
    host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$label" "$MOLECULES" "$STEPS" "$CORES" "$eager" "$base" "$max" "$skew" \
        "$status" "$pass" "$sim_ticks" "$sim_insts" "$commits" "$aborts" "$abort_rate" \
        "$eager_aborts" "$retries" "$wait_cycles" "$backoff_events" "$backoff_cycles" \
        "$max_consecutive" "$packet_bytes" "$xtt" "$host_seconds" >> "$summary"
    tail -n 1 "$summary"
done

cat "$summary"

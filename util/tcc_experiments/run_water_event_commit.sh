#!/usr/bin/env bash
# Compare guest polling with event-driven TCC commit completion on Water.
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/water_event_commit_20260821}
MOLECULES=${MOLECULES:-64}
STEPS=${STEPS:-3}
CORES=${CORES:-16}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
CASES=${CASES:-"polling:0:4:16 event:1:4:16 event_wide:1:1:64"}

gem5="$GEM5_ROOT/build/X86_TCC/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
binary="$SPLASH3_ROOT/codes/apps/water-nsquared/WATER-NSQUARED"
mkdir -p "$RESULT_ROOT"
summary="$RESULT_ROOT/summary.tsv"
printf 'case\tmolecules\tsteps\tcores\tevent_driven\toverhead_cycles\tbytes_per_cycle\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tabort_rate_pct\tretries\twait_cycles\tsuspends\twakeups\tevent_commits\tpacket_bytes\txtt\thost_seconds\n' > "$summary"

stat_sum() {
    awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for case_spec in $CASES; do
    old_ifs=$IFS; IFS=:; set -- $case_spec; IFS=$old_ifs
    label=$1; event_driven=$2; overhead=$3; width=$4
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
             --tcc-commit-overhead-cycles="$overhead"
             --tcc-commit-bytes-per-cycle="$width")
    if test "$event_driven" -eq 1; then
        command+=(--tcc-event-driven-commit)
    fi
    command+=(--cmd="$binary" --input="$input")
    printf '%q ' "${command[@]}" > "$out/command.txt"
    printf '\n' >> "$out/command.txt"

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
    sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "$stats")
    sim_insts=$(awk '$1 == "simInsts" {print $2; exit}' "$stats")
    commits=$(stat_sum "$stats" m_tm_commits)
    aborts=$(stat_sum "$stats" m_tm_aborts)
    retries=$(stat_sum "$stats" m_tcc_commit_retries)
    wait_cycles=$(stat_sum "$stats" m_tm_commit_wait_cycles)
    suspends=$(stat_sum "$stats" m_tcc_commit_suspends)
    wakeups=$(stat_sum "$stats" m_tcc_commit_wakeups)
    event_commits=$(stat_sum "$stats" m_tcc_event_commit_completions)
    packet_bytes=$(stat_sum "$stats" m_tcc_commit_packet_bytes)
    abort_rate=$(awk -v a="$aborts" -v c="$commits" \
        'BEGIN {n=a+c; if (n) printf "%.6f", 100*a/n; else print "0"}')
    xtt=$(sed -n 's/.*Exited Happily with XTT = \([^ ]*\).*/\1/p' \
        "$out/console.log" | tail -1)
    host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$label" "$MOLECULES" "$STEPS" "$CORES" "$event_driven" \
        "$overhead" "$width" "$status" "$pass" "$sim_ticks" \
        "$sim_insts" "$commits" "$aborts" "$abort_rate" "$retries" \
        "$wait_cycles" "$suspends" "$wakeups" "$event_commits" \
        "$packet_bytes" "$xtt" "$host_seconds" >> "$summary"
    tail -n 1 "$summary"
done

cat "$summary"

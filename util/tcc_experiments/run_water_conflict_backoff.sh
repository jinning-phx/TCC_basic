#!/usr/bin/env bash
# Compare Basic TCC with conflict-aware retry backoff on Water-Nsquared.
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/water_conflict_backoff_20260821}
MOLECULES=${MOLECULES:-"64 216"}
CORES=${CORES:-16}
STEPS=${STEPS:-1}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
BACKOFF_CASES=${BACKOFF_CASES:-"off:0:512:0 b4:4:128:15 b16:16:256:15 b64:64:512:15"}
EAGER_CONFLICT_ABORT=${EAGER_CONFLICT_ABORT:-0}
COMMIT_OVERHEAD_CYCLES=${COMMIT_OVERHEAD_CYCLES:-}
COMMIT_BYTES_PER_CYCLE=${COMMIT_BYTES_PER_CYCLE:-}

gem5="$GEM5_ROOT/build/X86_TCC/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
binary="$SPLASH3_ROOT/codes/apps/water-nsquared/WATER-NSQUARED"
mkdir -p "$RESULT_ROOT"

summary="$RESULT_ROOT/summary.tsv"
printf 'case\tmolecules\tcores\tbase_cycles\tmax_cycles\tskew_cycles\teager_abort\tcommit_overhead_cycles\tcommit_bytes_per_cycle\texit\tpass\tsim_ticks\tcommits\taborts\tabort_rate_pct\tretries\twait_cycles\tbackoff_events\tbackoff_cycles\tmax_consecutive\tpacket_bytes\txtt\thost_seconds\n' > "$summary"

stat_sum() {
    awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for molecules in $MOLECULES; do
    for case_spec in $BACKOFF_CASES; do
        old_ifs=$IFS
        IFS=:
        set -- $case_spec
        IFS=$old_ifs
        label=$1; base=$2; max=$3; skew=$4
        out="$RESULT_ROOT/water_n${molecules}_p${CORES}_${label}"
        mkdir -p "$out"
        input="$out/input.txt"
        printf '1.5e-16 %s %s 6\n-1 3000 %s 0\n%s 0.0\n' \
            "$molecules" "$STEPS" "$STEPS" "$CORES" > "$input"
        command=("$gem5" -d "$out" "$config" --ruby
                 --cpu-type=TimingSimpleCPU --num-cpus="$CORES"
                 --tcc-conflict-backoff-base-cycles="$base"
                 --tcc-conflict-backoff-max-cycles="$max"
                 --tcc-conflict-backoff-core-skew-cycles="$skew"
                 --cmd="$binary" --input="$input")
        if test "$EAGER_CONFLICT_ABORT" -eq 1; then
            command+=(--tcc-eager-conflict-abort)
        fi
        if test -n "$COMMIT_OVERHEAD_CYCLES"; then
            command+=(--tcc-commit-overhead-cycles="$COMMIT_OVERHEAD_CYCLES")
        fi
        if test -n "$COMMIT_BYTES_PER_CYCLE"; then
            command+=(--tcc-commit-bytes-per-cycle="$COMMIT_BYTES_PER_CYCLE")
        fi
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

        sim_ticks=0; commits=0; aborts=0; retries=0; wait_cycles=0
        backoff_events=0; backoff_cycles=0; max_consecutive=0; packet_bytes=0
        if test -s "$out/stats.txt"; then
            sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "$out/stats.txt")
            commits=$(stat_sum "$out/stats.txt" m_tm_commits)
            aborts=$(stat_sum "$out/stats.txt" m_tm_aborts)
            retries=$(stat_sum "$out/stats.txt" m_tcc_commit_retries)
            wait_cycles=$(stat_sum "$out/stats.txt" m_tm_commit_wait_cycles)
            backoff_events=$(stat_sum "$out/stats.txt" m_tcc_conflict_backoff_events)
            backoff_cycles=$(stat_sum "$out/stats.txt" m_tcc_conflict_backoff_cycles)
            max_consecutive=$(awk '$1 ~ /m_tcc_max_consecutive_conflict_aborts$/ && $2 > max {max=$2} END {print max+0}' "$out/stats.txt")
            packet_bytes=$(stat_sum "$out/stats.txt" m_tcc_commit_packet_bytes)
        fi
        abort_rate=$(awk -v a="$aborts" -v c="$commits" 'BEGIN {n=a+c; if (n) printf "%.6f", 100*a/n; else print "0"}')
        xtt=$(sed -n 's/.*Exited Happily with XTT = \([^ ]*\).*/\1/p' "$out/console.log" | tail -1)
        host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "$label" "$molecules" "$CORES" "$base" "$max" "$skew" \
            "$EAGER_CONFLICT_ABORT" "$COMMIT_OVERHEAD_CYCLES" \
            "$COMMIT_BYTES_PER_CYCLE" "$status" "$pass" "$sim_ticks" \
            "$commits" "$aborts" \
            "$abort_rate" "$retries" "$wait_cycles" "$backoff_events" \
            "$backoff_cycles" "$max_consecutive" "$packet_bytes" "$xtt" \
            "$host_seconds" >> "$summary"
    done
done

cat "$summary"

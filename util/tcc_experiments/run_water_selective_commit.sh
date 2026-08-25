#!/usr/bin/env bash
# Compare full TCC commit broadcast with conservative read-sharer multicast.
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/water_selective_commit_20260821}
MOLECULES=${MOLECULES:-64}
STEPS=${STEPS:-3}
CORES=${CORES:-16}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
CASES=${CASES:-"broadcast:0:1 selective:1:1"}
BACKOFF_BASE=${BACKOFF_BASE:-256}
BACKOFF_MAX=${BACKOFF_MAX:-2048}
BACKOFF_SKEW=${BACKOFF_SKEW:-15}
COMMIT_OVERHEAD=${COMMIT_OVERHEAD:-4}
COMMIT_BYTES=${COMMIT_BYTES:-16}

gem5="$GEM5_ROOT/build/X86_TCC/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
binary="$SPLASH3_ROOT/codes/apps/water-nsquared/WATER-NSQUARED"
mkdir -p "$RESULT_ROOT"
summary="$RESULT_ROOT/summary.tsv"
printf 'case\tmolecules\tsteps\tcores\tselective\tmin_lines\toverhead_cycles\tbytes_per_cycle\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tabort_rate_pct\tretries\twait_cycles\tpacket_lines\tpacket_bytes\trecipients\trecipients_saved\tzero_recipient_lines\tselective_packets\tselective_lines\tfallback_packets\tcontrol_messages\tcontrol_bytes\txtt\thost_seconds\n' > "$summary"

stat_sum() {
    awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for case_spec in $CASES; do
    old_ifs=$IFS; IFS=:; set -- $case_spec; IFS=$old_ifs
    label=$1; selective=$2; min_lines=${3:-1}
    out="$RESULT_ROOT/water_n${MOLECULES}_s${STEPS}_p${CORES}_${label}"
    mkdir -p "$out"
    input="$out/input.txt"
    printf '1.5e-16 %s %s 6\n-1 3000 %s 0\n%s 0.0\n' \
        "$MOLECULES" "$STEPS" "$STEPS" "$CORES" > "$input"
    command=("$gem5" -d "$out" "$config" --ruby
             --cpu-type=TimingSimpleCPU --num-cpus="$CORES"
             --tcc-eager-conflict-abort
             --tcc-conflict-backoff-base-cycles="$BACKOFF_BASE"
             --tcc-conflict-backoff-max-cycles="$BACKOFF_MAX"
             --tcc-conflict-backoff-core-skew-cycles="$BACKOFF_SKEW"
             --tcc-commit-overhead-cycles="$COMMIT_OVERHEAD"
             --tcc-commit-bytes-per-cycle="$COMMIT_BYTES")
    if test "$selective" -eq 1; then
        command+=(--tcc-selective-commit-broadcast
                  --tcc-selective-commit-min-lines="$min_lines")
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
    sim_ticks=0; sim_insts=0; commits=0; aborts=0; retries=0
    wait_cycles=0; packet_lines=0; packet_bytes=0; recipients=0
    recipients_saved=0; zero_lines=0; selective_packets=0
    selective_lines=0; fallback_packets=0; control_messages=0; control_bytes=0
    if test -s "$stats"; then
        sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "$stats")
        sim_insts=$(awk '$1 == "simInsts" {print $2; exit}' "$stats")
        commits=$(stat_sum "$stats" m_tm_commits)
        aborts=$(stat_sum "$stats" m_tm_aborts)
        retries=$(stat_sum "$stats" m_tcc_commit_retries)
        wait_cycles=$(stat_sum "$stats" m_tm_commit_wait_cycles)
        packet_lines=$(stat_sum "$stats" m_tcc_commit_packet_lines)
        packet_bytes=$(stat_sum "$stats" m_tcc_commit_packet_bytes)
        recipients=$(stat_sum "$stats" m_tcc_commit_recipients)
        recipients_saved=$(stat_sum "$stats" m_tcc_commit_recipients_saved)
        zero_lines=$(stat_sum "$stats" m_tcc_commit_lines_without_recipients)
        selective_packets=$(stat_sum "$stats" m_tcc_selective_commit_packets)
        selective_lines=$(stat_sum "$stats" m_tcc_selective_commit_lines)
        fallback_packets=$(stat_sum "$stats" m_tcc_selective_fallback_packets)
        control_messages=$(awk '$1 == "system.ruby.network.msg_count.Control" {print $2; exit}' "$stats")
        control_bytes=$(awk '$1 == "system.ruby.network.msg_byte.Control" {print $2; exit}' "$stats")
    fi
    abort_rate=$(awk -v a="$aborts" -v c="$commits" 'BEGIN {n=a+c; if (n) printf "%.6f", 100*a/n; else print "0"}')
    xtt=$(sed -n 's/.*Exited Happily with XTT = \([^ ]*\).*/\1/p' "$out/console.log" | tail -1)
    host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$label" "$MOLECULES" "$STEPS" "$CORES" "$selective" \
        "$min_lines" "$COMMIT_OVERHEAD" "$COMMIT_BYTES" "$status" "$pass" \
        "$sim_ticks" "$sim_insts" "$commits" "$aborts" "$abort_rate" "$retries" \
        "$wait_cycles" "$packet_lines" "$packet_bytes" "$recipients" \
        "$recipients_saved" "$zero_lines" "$selective_packets" \
        "$selective_lines" "$fallback_packets" "$control_messages" "$control_bytes" \
        "$xtt" "$host_seconds" >> "$summary"
    tail -n 1 "$summary"
done

cat "$summary"

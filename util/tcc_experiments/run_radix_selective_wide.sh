#!/usr/bin/env bash
# Compare full and selective TCC commit propagation on transactional Radix.
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/radix_selective_wide}
CORES=${CORES:-"8 16"}
CASES=${CASES:-"full:0:1 selective:1:1"}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
NUM_KEYS=${NUM_KEYS:-262144}
RADIX=${RADIX:-1024}
MAX_KEY=${MAX_KEY:-67108864}

gem5=${GEM5_ROOT}/build/X86_TCC/gem5.opt
config=${GEM5_ROOT}/configs/deprecated/example/se.py
binary=${SPLASH3_ROOT}/codes/kernels/radix/RADIX_HIST_TX_FIXED
mkdir -p "${RESULT_ROOT}"

summary=${RESULT_ROOT}/summary.tsv
printf 'case\tcores\tselective\tmin_lines\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tretries\twait_cycles\tpacket_lines\tpacket_bytes\trecipients\trecipients_saved\tzero_recipient_lines\tselective_packets\tselective_lines\tfallback_packets\tnetwork_messages\thost_seconds\n' > "${summary}"

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" {sum += $2}
        END {printf "%.0f", sum + 0}' "$1"
}

for cores in ${CORES}; do
    for case_spec in ${CASES}; do
        old_ifs=${IFS}; IFS=:; set -- ${case_spec}; IFS=${old_ifs}
        label=$1
        selective=$2
        min_lines=${3:-1}
        out=${RESULT_ROOT}/p${cores}_${label}
        mkdir -p "${out}"
        options="-p${cores} -n${NUM_KEYS} -r${RADIX} -m${MAX_KEY} -t"
        command=(
            "${gem5}" -d "${out}" "${config}"
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}"
            --tcc-eager-conflict-abort
            --tcc-conflict-backoff-base-cycles=256
            --tcc-conflict-backoff-max-cycles=2048
            --tcc-conflict-backoff-core-skew-cycles=15
            --tcc-commit-overhead-cycles=1
            --tcc-commit-bytes-per-cycle=64
        )
        if test "${selective}" -eq 1; then
            command+=(--tcc-selective-commit-broadcast
                      --tcc-selective-commit-min-lines="${min_lines}")
        fi
        command+=(--cmd="${binary}" --options="${options}")
        printf '%q ' "${command[@]}" > "${out}/command.txt"
        printf '\n' >> "${out}/command.txt"

        /usr/bin/time -p -o "${out}/host_time.txt" \
            timeout "${RUN_TIMEOUT}" "${command[@]}" \
            > "${out}/console.log" 2>&1
        status=$?
        printf '%s\n' "${status}" > "${out}/exit_code.txt"

        pass=0
        if test "${status}" -eq 0 &&
           grep -q 'PASSED: All keys in place.' "${out}/console.log" &&
           ! grep -Eq 'fatal:|panic:|ERROR:|Simulated exit code not 0' \
               "${out}/console.log"; then
            pass=1
        fi

        stats=${out}/stats.txt
        sim_ticks=0; sim_insts=0; commits=0; aborts=0; retries=0
        wait_cycles=0; packet_lines=0; packet_bytes=0; recipients=0
        recipients_saved=0; zero_recipient_lines=0; selective_packets=0
        selective_lines=0; fallback_packets=0; network_messages=0
        if test -s "${stats}"; then
            sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "${stats}")
            sim_insts=$(awk '$1 == "simInsts" {print $2; exit}' "${stats}")
            commits=$(stat_sum "${stats}" m_tm_commits)
            aborts=$(stat_sum "${stats}" m_tm_aborts)
            retries=$(stat_sum "${stats}" m_tcc_commit_retries)
            wait_cycles=$(stat_sum "${stats}" m_tm_commit_wait_cycles)
            packet_lines=$(stat_sum "${stats}" m_tcc_commit_packet_lines)
            packet_bytes=$(stat_sum "${stats}" m_tcc_commit_packet_bytes)
            recipients=$(stat_sum "${stats}" m_tcc_commit_recipients)
            recipients_saved=$(stat_sum "${stats}" m_tcc_commit_recipients_saved)
            zero_recipient_lines=$(stat_sum \
                "${stats}" m_tcc_commit_lines_without_recipients)
            selective_packets=$(stat_sum \
                "${stats}" m_tcc_selective_commit_packets)
            selective_lines=$(stat_sum \
                "${stats}" m_tcc_selective_commit_lines)
            fallback_packets=$(stat_sum \
                "${stats}" m_tcc_selective_fallback_packets)
            network_messages=$(awk '$1 ~ /total_msg_count$/ {sum += $2}
                END {printf "%.0f", sum + 0}' "${stats}")
        fi
        host_seconds=$(awk '$1 == "real" {print $2; exit}' \
            "${out}/host_time.txt")
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "${label}" "${cores}" "${selective}" "${min_lines}" \
            "${status}" "${pass}" \
            "${sim_ticks}" "${sim_insts}" "${commits}" "${aborts}" \
            "${retries}" "${wait_cycles}" "${packet_lines}" \
            "${packet_bytes}" "${recipients}" "${recipients_saved}" \
            "${zero_recipient_lines}" "${selective_packets}" \
            "${selective_lines}" "${fallback_packets}" "${network_messages}" \
            "${host_seconds}" >> "${summary}"
        tail -n 1 "${summary}"
    done
done

cat "${summary}"

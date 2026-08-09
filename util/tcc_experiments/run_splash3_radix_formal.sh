#!/usr/bin/env bash
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/splash3_radix_formal_20260809}
RUN_TIMEOUT=${RUN_TIMEOUT:-30m}
MODES=${MODES:-"mesi basic fifo adaptive"}
CORES=${CORES:-"2 4 8 16"}
NUM_KEYS=${NUM_KEYS:-262144}
RADIX=${RADIX:-1024}
MAX_KEY=${MAX_KEY:-67108864}

config=${GEM5_ROOT}/configs/deprecated/example/se.py
plain_binary=${SPLASH3_ROOT}/codes/kernels/radix/RADIX_PLAIN
tcc_binary=${SPLASH3_ROOT}/codes/kernels/radix/RADIX_HIST_TX_FIXED

test -x "${plain_binary}"
test -x "${tcc_binary}"
mkdir -p "${RESULT_ROOT}"

summary=${RESULT_ROOT}/summary.tsv
printf 'mode\tcores\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tretries\twait_cycles\tpacket_bytes\thost_seconds\n' > "${summary}"

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f", total + 0 }' "$1"
}

for mode in ${MODES}; do
    case "${mode}" in
        mesi)
            build=X86_MESI_Two_Level
            binary=${plain_binary}
            ;;
        basic)
            build=X86_TCC
            binary=${tcc_binary}
            ;;
        fifo)
            build=X86_TCC_OPT
            binary=${tcc_binary}
            ;;
        adaptive)
            build=X86_TCC_ADAPT
            binary=${tcc_binary}
            ;;
        *)
            printf 'unknown mode: %s\n' "${mode}" >&2
            exit 2
            ;;
    esac
    gem5=${GEM5_ROOT}/build/${build}/gem5.opt
    test -x "${gem5}"

    for cores in ${CORES}; do
        out=${RESULT_ROOT}/${mode}_p${cores}
        mkdir -p "${out}"
        options="-p${cores} -n${NUM_KEYS} -r${RADIX} -m${MAX_KEY} -t"
        command=(
            "${gem5}" -d "${out}" "${config}"
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}"
            --cmd="${binary}" --options="${options}"
        )
        printf '%q ' "${command[@]}" > "${out}/command.txt"
        printf '\n' >> "${out}/command.txt"
        /usr/bin/time -p -o "${out}/host_time.txt" \
            timeout "${RUN_TIMEOUT}" "${command[@]}" \
            > "${out}/console.log" 2>&1
        status=$?

        pass=0
        grep -q 'PASSED: All keys in place.' "${out}/console.log" && pass=1
        sim_ticks=0
        sim_insts=0
        commits=0
        aborts=0
        retries=0
        wait_cycles=0
        packet_bytes=0
        if test -s "${out}/stats.txt"; then
            sim_ticks=$(awk '$1 == "simTicks" { print $2; exit }' "${out}/stats.txt")
            sim_insts=$(stat_sum "${out}/stats.txt" 'simInsts')
            commits=$(stat_sum "${out}/stats.txt" 'm_tm_commits')
            aborts=$(stat_sum "${out}/stats.txt" 'm_tm_aborts')
            retries=$(stat_sum "${out}/stats.txt" 'm_tcc_commit_retries')
            wait_cycles=$(stat_sum "${out}/stats.txt" 'm_tm_commit_wait_cycles')
            packet_bytes=$(stat_sum "${out}/stats.txt" 'm_tcc_commit_packet_bytes')
        fi
        host_seconds=$(awk '$1 == "real" { print $2; exit }' "${out}/host_time.txt")
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "${mode}" "${cores}" "${status}" "${pass}" "${sim_ticks}" \
            "${sim_insts}" "${commits}" "${aborts}" "${retries}" \
            "${wait_cycles}" "${packet_bytes}" "${host_seconds}" >> "${summary}"
        printf '%s p%s: exit=%s pass=%s simTicks=%s host=%ss\n' \
            "${mode}" "${cores}" "${status}" "${pass}" \
            "${sim_ticks}" "${host_seconds}"
    done
done

cat "${summary}"

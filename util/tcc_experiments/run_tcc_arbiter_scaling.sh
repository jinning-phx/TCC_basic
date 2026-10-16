#!/usr/bin/env bash
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/tcc_arbiter_pthread_v25}
RUN_TIMEOUT=${RUN_TIMEOUT:-2m}
MODES=${MODES:-"basic fifo adaptive"}
CORES=${CORES:-"2 4 8 16"}
EXTRA_GEM5_ARGS=${EXTRA_GEM5_ARGS:-}
read -r -a extra_gem5_args <<< "${EXTRA_GEM5_ARGS}"

binary=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25
source=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25.c
config=${GEM5_ROOT}/configs/deprecated/example/se.py

gcc -O2 -static -pthread -I "${GEM5_ROOT}/include" \
    "${source}" -o "${binary}"
mkdir -p "${RESULT_ROOT}"
printf 'mode\tcores\texit\tpass\tsim_ticks\tcommits\taborts\tretries\twait_cycles\thost_seconds\n' \
    > "${RESULT_ROOT}/summary.tsv"

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

for mode in ${MODES}; do
    case "${mode}" in
        basic) build=X86_TCC ;;
        fifo) build=X86_TCC_OPT ;;
        adaptive) build=X86_TCC_ADAPT ;;
    esac
    for cores in ${CORES}; do
        out=${RESULT_ROOT}/${mode}_p${cores}
        mkdir -p "${out}"
        /usr/bin/time -p -o "${out}/host_time.txt" \
            timeout "${RUN_TIMEOUT}" \
            "${GEM5_ROOT}/build/${build}/gem5.opt" -d "${out}" "${config}" \
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}" \
            --cmd="${binary}" --options="${cores}" \
            "${extra_gem5_args[@]}" \
            > "${out}/console.log" 2>&1
        status=$?
        pass=0
        grep -q '^PASS:' "${out}/console.log" && pass=1
        sim_ticks=0
        commits=0
        aborts=0
        retries=0
        wait_cycles=0
        if test -s "${out}/stats.txt"; then
            sim_ticks=$(awk '$1 == "simTicks" { print $2; exit }' "${out}/stats.txt")
            commits=$(stat_sum "${out}/stats.txt" m_tm_commits)
            aborts=$(stat_sum "${out}/stats.txt" m_tm_aborts)
            retries=$(stat_sum "${out}/stats.txt" m_tcc_commit_retries)
            wait_cycles=$(stat_sum "${out}/stats.txt" m_tm_commit_wait_cycles)
        fi
        host_seconds=$(awk '$1 == "real" { print $2; exit }' "${out}/host_time.txt")
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "${mode}" "${cores}" "${status}" "${pass}" "${sim_ticks}" \
            "${commits}" "${aborts}" "${retries}" "${wait_cycles}" \
            "${host_seconds}" >> "${RESULT_ROOT}/summary.tsv"
    done
done

cat "${RESULT_ROOT}/summary.tsv"

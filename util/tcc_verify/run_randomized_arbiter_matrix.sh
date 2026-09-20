#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_randomized_arbiter}
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
SOURCE=${GEM5_ROOT}/tests/tm/tcc_randomized_linearization.c
BINARY=${GEM5_ROOT}/tests/tm/tcc_randomized_linearization_v25
ITERATIONS=${ITERATIONS:-128}
SEEDS=${SEEDS:-"1 19 73"}
RUN_TIMEOUT=${RUN_TIMEOUT:-120s}
CFLAGS="-O0 -g -std=gnu11 -static -nostdlib -nostartfiles -nodefaultlibs -I${GEM5_ROOT}/include -I${GEM5_ROOT}/util/m5/src"

mkdir -p "${RESULT_ROOT}"
printf 'mode\tseed\texit\tprogram_pass\tprojection_pass\ttrace_pass\tevents\tcommits\taborts\tabort_rate_pct\tcommit_wait_cycles\tmax_commit_wait_cycles\ttimestamp_hol_cycles\tsim_ticks\n' > "${RESULT_ROOT}/summary.tsv"

for seed in ${SEEDS}; do
    gcc ${CFLAGS} -DRANDOM_SEED="${seed}" -DITERATIONS="${ITERATIONS}" \
        -o "${BINARY}" "${SOURCE}" \
        "${GEM5_ROOT}/util/m5/build/x86/out/libm5.a"
    cell_start_hex=$(nm -n "${BINARY}" | awk '$3 == "cells" {print "0x" $1; exit}')
    cell_start=$((cell_start_hex))
    cell_end=$((cell_start + 8 * 64))

    for mode in basic fifo timestamp; do
        out="${RESULT_ROOT}/${mode}_seed_${seed}"
        rm -rf "${out}"
        mkdir -p "${out}"
        extra=()
        case "${mode}" in
            basic) gem5="${GEM5_ROOT}/build/X86_TCC/gem5.opt" ;;
            fifo) gem5="${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt" ;;
            timestamp)
                gem5="${GEM5_ROOT}/build/X86_TCC/gem5.opt"
                extra+=(--tcc-timestamp-commit-arbiter)
                ;;
        esac

        set +e
        timeout "${RUN_TIMEOUT}" "${gem5}" --debug-flags=RubySequencer \
            --debug-file=debug.log -d "${out}" "${CONFIG}" --ruby \
            --cpu-type=TimingSimpleCPU --num-cpus=2 --cmd="${BINARY}" \
            "${extra[@]}" > "${out}/console.log" 2>&1
        status=$?
        set -e

        program_pass=0
        grep -q '^PASS: randomized transactions' "${out}/console.log" && program_pass=1
        python3 -c 'import json,sys; start=int(sys.argv[1]); end=int(sys.argv[2]); print(json.dumps({hex(a): 0 for a in range(start, end)}))' \
            "${cell_start}" "${cell_end}" > "${out}/initial.json"
        projection_pass=0
        if python3 "${GEM5_ROOT}/util/tcc_verify/project_gem5_tcc_trace.py" \
            --address-range "${cell_start}:${cell_end}" \
            --stats "${out}/stats.txt" \
            --summary-json "${out}/projection.json" \
            "${out}/debug.log" "${out}/trace.jsonl" \
            > "${out}/projection.log" 2>&1; then
            projection_pass=1
        fi
        trace_pass=0
        if (( projection_pass )) && \
           python3 "${GEM5_ROOT}/util/tcc_verify/check_tcc_trace.py" \
            --initial-memory "${out}/initial.json" \
            --address-range "${cell_start}:${cell_end}" \
            "${out}/trace.jsonl" > "${out}/checker.log" 2>&1; then
            trace_pass=1
        fi

        events=$(wc -l < "${out}/trace.jsonl")
        read -r commits aborts waits max_wait hol ticks < <(
            awk '$1 ~ /m_tm_commits$/ {c += $2}
                 $1 ~ /m_tm_aborts$/ {a += $2}
                 $1 ~ /m_tm_commit_wait_cycles$/ {w += $2}
                 $1 ~ /m_tm_max_commit_wait_cycles$/ {if ($2 > mw) mw = $2}
                 $1 ~ /m_tcc_timestamp_wait_cycles$/ {h += $2}
                 $1 == "simTicks" {t = $2}
                 END {print c+0, a+0, w+0, mw+0, h+0, t+0}' "${out}/stats.txt")
        abort_rate=$(awk -v c="${commits}" -v a="${aborts}" 'BEGIN {printf "%.4f", 100*a/(a+c)}')
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "${mode}" "${seed}" "${status}" "${program_pass}" "${projection_pass}" \
            "${trace_pass}" "${events}" "${commits}" "${aborts}" "${abort_rate}" \
            "${waits}" "${max_wait}" "${hol}" "${ticks}" >> "${RESULT_ROOT}/summary.tsv"
    done
done

cat "${RESULT_ROOT}/summary.tsv"
awk -F '\t' 'NR > 1 && ($3 != 0 || $4 != 1 || $5 != 1 || $6 != 1 || $8 != 2 * iter) {failed = 1} END {exit failed}' \
    iter="${ITERATIONS}" "${RESULT_ROOT}/summary.tsv"

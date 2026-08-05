#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/splash3_lu_tcc_basic_n128_rankfix}
GEM5_BUILD=${GEM5_BUILD:-X86_TCC}
MATRIX_SIZE=${MATRIX_SIZE:-128}
BLOCK_SIZE=${BLOCK_SIZE:-16}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}

binary=${SPLASH3_ROOT}/codes/kernels/lu/contiguous_blocks/LU
gem5=${GEM5_ROOT}/build/${GEM5_BUILD}/gem5.opt
config=${GEM5_ROOT}/configs/deprecated/example/se.py

test -x "${binary}"
test -x "${gem5}"
mkdir -p "${RESULT_ROOT}"

for cores in 2 4 8 16; do
    out=${RESULT_ROOT}/p${cores}
    mkdir -p "${out}"
    command=(
        "${gem5}" -d "${out}" "${config}"
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}"
        --cmd="${binary}"
        --options="-p${cores} -n${MATRIX_SIZE} -b${BLOCK_SIZE} -t"
    )
    printf '%q ' "${command[@]}" > "${out}/command.txt"
    printf '\n' >> "${out}/command.txt"
    /usr/bin/time -p -o "${out}/host_time.txt" \
        timeout "${RUN_TIMEOUT}" "${command[@]}" \
        > "${out}/console.log" 2>&1
    grep -q 'TEST PASSED' "${out}/console.log"
    test -s "${out}/stats.txt"
    printf 'p=%s: ' "${cores}"
    grep -E 'TEST PASSED|Exiting @ tick' "${out}/console.log" \
        | tr '\n' ' '
    printf '\n'
done

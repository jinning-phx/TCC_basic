#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_protocol_transition_directed}
GEM5=${GEM5_ROOT}/build/X86_TCC/gem5.opt
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
BINARY=${GEM5_ROOT}/tests/tm/tcc_l1_replacement_v25
RUN_TIMEOUT=${RUN_TIMEOUT:-90s}
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-/home/bxcui/miniconda3/lib}

make -C "${GEM5_ROOT}/tests/tm" tcc_l1_replacement_v25
mkdir -p "${RESULT_ROOT}"
rm -f "${RESULT_ROOT}/console.log" "${RESULT_ROOT}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${RESULT_ROOT}" "${CONFIG}" --ruby \
    --cpu-type=TimingSimpleCPU --num-cpus=1 --cmd="${BINARY}" \
    > "${RESULT_ROOT}/console.log" 2>&1

grep -q '^PASS: same-set accesses completed' "${RESULT_ROOT}/console.log"
grep -Eq 'L1Cache[[:space:]]+Replacement[[:space:]]+V>I' \
    "${RESULT_ROOT}/protocol.log"

echo "PASS: observed L1Cache V + Replacement -> I"

#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_protocol_transition_directed}
GEM5=${GEM5_ROOT}/build/X86_TCC/gem5.opt
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
REPLACEMENT_BINARY=${GEM5_ROOT}/tests/tm/tcc_l1_replacement_v25
COLLISION_BINARY=${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25
READ_COLLISION_BINARY=${GEM5_ROOT}/tests/tm/tcc_phase_read_collision_v25
READ_COLLECT_BINARY=${GEM5_ROOT}/tests/tm/tcc_read_collect_collision_v25
RUN_TIMEOUT=${RUN_TIMEOUT:-90s}
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-/home/bxcui/miniconda3/lib}

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_l1_replacement_v25 tcc_phase_collision_v25 \
    tcc_phase_read_collision_v25 tcc_read_collect_collision_v25
mkdir -p "${RESULT_ROOT}"
rm -f "${RESULT_ROOT}/console.log" "${RESULT_ROOT}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${RESULT_ROOT}" "${CONFIG}" --ruby \
    --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --cmd="${REPLACEMENT_BINARY}" \
    > "${RESULT_ROOT}/console.log" 2>&1

grep -q '^PASS: same-set accesses completed' "${RESULT_ROOT}/console.log"
grep -Eq 'L1Cache[[:space:]]+Replacement[[:space:]]+V>I' \
    "${RESULT_ROOT}/protocol.log"

echo "PASS: observed L1Cache V + Replacement -> I"

collision_out=${RESULT_ROOT}/phase_collision
mkdir -p "${collision_out}"
rm -f "${collision_out}/console.log" "${collision_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${collision_out}" "${CONFIG}" --ruby \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${COLLISION_BINARY}" \
    > "${collision_out}/console.log" 2>&1

grep -q '^PASS: compatibility accesses overlapped' \
    "${collision_out}/console.log"
grep -Eq 'Directory[[:space:]]+CommitData[[:space:]]+W>W' \
    "${collision_out}/protocol.log"
grep -Eq 'Directory[[:space:]]+Write[[:space:]]+C>C' \
    "${collision_out}/protocol.log"
grep -Eq 'Directory[[:space:]]+Read[[:space:]]+A>A' \
    "${collision_out}/protocol.log"

echo "PASS: observed Directory W+CommitData, C+Write, and A+Read"

read_collision_out=${RESULT_ROOT}/phase_read_collision
mkdir -p "${read_collision_out}"
rm -f "${read_collision_out}/console.log" \
    "${read_collision_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${read_collision_out}" "${CONFIG}" --ruby \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${READ_COLLISION_BINARY}" \
    > "${read_collision_out}/console.log" 2>&1

grep -q '^PASS: compatibility accesses overlapped' \
    "${read_collision_out}/console.log"
grep -Eq 'Directory[[:space:]]+Read[[:space:]]+P>P' \
    "${read_collision_out}/protocol.log"
grep -Eq 'Directory[[:space:]]+Read[[:space:]]+A>A' \
    "${read_collision_out}/protocol.log"

echo "PASS: observed Directory P+Read and A+Read"

read_collect_out=${RESULT_ROOT}/read_collect_collision
mkdir -p "${read_collect_out}"
rm -f "${read_collect_out}/console.log" \
    "${read_collect_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${read_collect_out}" "${CONFIG}" --ruby \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${READ_COLLECT_BINARY}" \
    > "${read_collect_out}/console.log" 2>&1

grep -q '^PASS: cold reads serialized with commit-data collection' \
    "${read_collect_out}/console.log"
grep -Eq 'Directory[[:space:]]+CommitData[[:space:]]+R>R' \
    "${read_collect_out}/protocol.log"
grep -Eq 'Directory[[:space:]]+Read[[:space:]]+C>C' \
    "${read_collect_out}/protocol.log"

echo "PASS: observed Directory R+CommitData and C+Read"

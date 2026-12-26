#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../.." && pwd)}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_protocol_transition_directed}
GEM5=${GEM5_BIN:-${GEM5_ROOT}/build/X86_TCC/gem5.opt}
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
REPLACEMENT_BINARY=${GEM5_ROOT}/tests/tm/tcc_l1_replacement_v25
COLLISION_BINARY=${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25
READ_COLLISION_BINARY=${GEM5_ROOT}/tests/tm/tcc_phase_read_collision_v25
READ_COLLECT_BINARY=${GEM5_ROOT}/tests/tm/tcc_read_collect_collision_v25
STALE_REFILL_BINARY=${GEM5_ROOT}/tests/tm/tcc_stale_refill_commit_v25
TRANSACTIONAL_RMW_BINARY=${GEM5_ROOT}/tests/tm/tcc_transactional_rmw_v25
PUBLISH_WRITE_BINARY=${GEM5_ROOT}/tests/tm/tcc_publish_write_collision_v25
RELEASE_WRITE_BINARY=${GEM5_ROOT}/tests/tm/tcc_release_write_collision_v25
STORE_COMMIT_BINARY=${GEM5_ROOT}/tests/tm/tcc_store_commit_collision_v25
STORE_WRITE_BINARY=${GEM5_ROOT}/tests/tm/tcc_store_write_collision_v25
IFETCH_COMMIT_BINARY=${GEM5_ROOT}/tests/tm/tcc_ifetch_commit_collision_v25
IFETCH_WRITE_BINARY=${GEM5_ROOT}/tests/tm/tcc_ifetch_write_collision_v25
BLOCKING_COMMIT_BINARY=${GEM5_ROOT}/tests/tm/tcc_blocking_commit_boundary_v25
RUN_TIMEOUT=${RUN_TIMEOUT:-90s}
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-}
SLOW_NETWORK_ARGS=(
    -P 'system.ruby.network.ext_links[0].latency=30'
    -P 'system.ruby.network.ext_links[1].latency=30'
    -P 'system.ruby.network.ext_links[2].latency=30'
    -P 'system.ruby.network.int_links[0].latency=30'
    -P 'system.ruby.network.int_links[1].latency=30'
    -P 'system.ruby.network.int_links[2].latency=30'
    -P 'system.ruby.network.int_links[3].latency=30'
    -P 'system.ruby.network.int_links[4].latency=30'
    -P 'system.ruby.network.int_links[5].latency=30'
)

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_l1_replacement_v25 tcc_phase_collision_v25 \
    tcc_phase_read_collision_v25 tcc_read_collect_collision_v25 \
    tcc_stale_refill_commit_v25 \
    tcc_transactional_rmw_v25 \
    tcc_publish_write_collision_v25 tcc_release_write_collision_v25 \
    tcc_store_commit_collision_v25 tcc_store_write_collision_v25 \
    tcc_ifetch_commit_collision_v25 tcc_ifetch_write_collision_v25 \
    tcc_blocking_commit_boundary_v25
mkdir -p "${RESULT_ROOT}"
rm -f "${RESULT_ROOT}/console.log" "${RESULT_ROOT}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${RESULT_ROOT}" "${CONFIG}" --ruby --tcc-event-driven-commit \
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
    -d "${collision_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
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
    -d "${read_collision_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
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
    -d "${read_collect_out}" "${CONFIG}" \
    "${SLOW_NETWORK_ARGS[@]}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${READ_COLLECT_BINARY}" \
    > "${read_collect_out}/console.log" 2>&1

grep -q '^PASS: cold reads serialized with commit-data collection' \
    "${read_collect_out}/console.log"
grep -Eq 'Directory[[:space:]]+Read[[:space:]]+C>C' \
    "${read_collect_out}/protocol.log"

echo "PASS: observed Directory C+Read"

stale_refill_out=${RESULT_ROOT}/stale_refill_commit
mkdir -p "${stale_refill_out}"
rm -f "${stale_refill_out}/console.log" \
    "${stale_refill_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${stale_refill_out}" "${CONFIG}" \
    "${SLOW_NETWORK_ARGS[@]}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${STALE_REFILL_BINARY}" \
    > "${stale_refill_out}/console.log" 2>&1

grep -q '^PASS: cold reads serialized with commit-data collection' \
    "${stale_refill_out}/console.log"
grep -Eq 'L1Cache[[:space:]]+Commit[[:space:]]+IL>ILP' \
    "${stale_refill_out}/protocol.log"
grep -Eq 'L1Cache[[:space:]]+Data[[:space:]]+ILP>I' \
    "${stale_refill_out}/protocol.log"

echo "PASS: transient load refill was invalidated before commit acknowledgement"

transactional_rmw_out=${RESULT_ROOT}/transactional_rmw
mkdir -p "${transactional_rmw_out}"
rm -f "${transactional_rmw_out}/console.log" \
    "${transactional_rmw_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${transactional_rmw_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-strict-commit-boundary --cmd="${TRANSACTIONAL_RMW_BINARY}" \
    > "${transactional_rmw_out}/console.log" 2>&1

grep -q '^PASS: transactional RMW remained private until commit' \
    "${transactional_rmw_out}/console.log"
rmw_line=$(grep -Em1 'Directory[[:space:]]+CommitData' \
    "${transactional_rmw_out}/protocol.log" |
    sed -E 's/.*line (0x[0-9a-f]+)\].*/\1/')
test -n "${rmw_line}"
grep -Eq "L1Cache[[:space:]]+Load[[:space:]]+I>IL.*line ${rmw_line}" \
    "${transactional_rmw_out}/protocol.log"
if grep -Eq "L1Cache[[:space:]]+Store.*line ${rmw_line}" \
    "${transactional_rmw_out}/protocol.log"; then
    echo "FAIL: transactional RMW exposed a compatibility Store" >&2
    exit 1
fi

echo "PASS: transactional x86 RMW read used LD and exposed no pre-commit Store"

publish_write_out=${RESULT_ROOT}/publish_write_collision
mkdir -p "${publish_write_out}"
rm -f "${publish_write_out}/console.log" \
    "${publish_write_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${publish_write_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${PUBLISH_WRITE_BINARY}" \
    > "${publish_write_out}/console.log" 2>&1

grep -q '^PASS: delayed writes serialized with publish and release' \
    "${publish_write_out}/console.log"
grep -Eq 'Directory[[:space:]]+Write[[:space:]]+P>P' \
    "${publish_write_out}/protocol.log"

echo "PASS: observed Directory P+Write"

release_write_out=${RESULT_ROOT}/release_write_collision
mkdir -p "${release_write_out}"
rm -f "${release_write_out}/console.log" \
    "${release_write_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${release_write_out}" "${CONFIG}" \
    "${SLOW_NETWORK_ARGS[@]}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${RELEASE_WRITE_BINARY}" \
    > "${release_write_out}/console.log" 2>&1

grep -q '^PASS: delayed writes serialized with publish and release' \
    "${release_write_out}/console.log"
grep -Eq 'Directory[[:space:]]+Write[[:space:]]+A>A' \
    "${release_write_out}/protocol.log"

echo "PASS: observed Directory A+Write with 30-cycle network links"

store_commit_out=${RESULT_ROOT}/store_commit_collision
mkdir -p "${store_commit_out}"
rm -f "${store_commit_out}/console.log" \
    "${store_commit_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${store_commit_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${STORE_COMMIT_BINARY}" \
    > "${store_commit_out}/console.log" 2>&1

grep -q '^PASS: cold stores serialized with remote transaction commits' \
    "${store_commit_out}/console.log"
grep -Eq 'L1Cache[[:space:]]+Commit[[:space:]]+IW>IWP' \
    "${store_commit_out}/protocol.log"
grep -Eq 'L1Cache[[:space:]]+Data[[:space:]]+IWP>I' \
    "${store_commit_out}/protocol.log"

echo "PASS: observed L1Cache IW+Commit poison followed by stale refill discard"

store_write_out=${RESULT_ROOT}/store_write_collision
mkdir -p "${store_write_out}"
rm -f "${store_write_out}/console.log" \
    "${store_write_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${store_write_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${STORE_WRITE_BINARY}" \
    > "${store_write_out}/console.log" 2>&1

grep -q '^PASS: hit writes serialized with remote cold stores' \
    "${store_write_out}/console.log"
grep -Eq 'L1Cache[[:space:]]+OtherWrite[[:space:]]+IW>IW' \
    "${store_write_out}/protocol.log"

echo "PASS: observed L1Cache IW+OtherWrite"

ifetch_commit_out=${RESULT_ROOT}/ifetch_commit_collision
mkdir -p "${ifetch_commit_out}"
rm -f "${ifetch_commit_out}/console.log" \
    "${ifetch_commit_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${ifetch_commit_out}" "${CONFIG}" \
    "${SLOW_NETWORK_ARGS[@]}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${IFETCH_COMMIT_BINARY}" \
    > "${ifetch_commit_out}/console.log" 2>&1

grep -q '^PASS: instruction misses serialized with remote transaction commits' \
    "${ifetch_commit_out}/console.log"
grep -Eq 'L1Cache[[:space:]]+Commit[[:space:]]+II>IIP' \
    "${ifetch_commit_out}/protocol.log"
grep -Eq 'L1Cache[[:space:]]+Data[[:space:]]+IIP>I' \
    "${ifetch_commit_out}/protocol.log"

echo "PASS: observed L1Cache II+Commit poison followed by stale refill discard"

ifetch_write_out=${RESULT_ROOT}/ifetch_write_collision
mkdir -p "${ifetch_write_out}"
rm -f "${ifetch_write_out}/console.log" \
    "${ifetch_write_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${ifetch_write_out}" "${CONFIG}" \
    "${SLOW_NETWORK_ARGS[@]}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${IFETCH_WRITE_BINARY}" \
    > "${ifetch_write_out}/console.log" 2>&1

grep -q '^PASS: instruction misses serialized with remote writes' \
    "${ifetch_write_out}/console.log"
grep -Eq 'L1Cache[[:space:]]+OtherWrite[[:space:]]+II>II' \
    "${ifetch_write_out}/protocol.log"

echo "PASS: observed L1Cache II+OtherWrite with 30-cycle network links"

blocking_commit_out=${RESULT_ROOT}/blocking_commit_boundary
mkdir -p "${blocking_commit_out}"
rm -f "${blocking_commit_out}/console.log" \
    "${blocking_commit_out}/protocol.log"

LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
timeout "${RUN_TIMEOUT}" "${GEM5}" \
    --debug-flags=ProtocolTrace --debug-file=protocol.log \
    -d "${blocking_commit_out}" "${CONFIG}" --ruby --tcc-event-driven-commit \
    --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-strict-commit-boundary --cmd="${BLOCKING_COMMIT_BINARY}" \
    > "${blocking_commit_out}/console.log" 2>&1

grep -q '^PASS: TCOMMIT blocked until collect/publish/release completed' \
    "${blocking_commit_out}/console.log"
if grep -Eq 'L1Cache[[:space:]]+OwnCommit[[:space:]]+(V|IL|II)>' \
    "${blocking_commit_out}/protocol.log"; then
    echo "FAIL: blocking TCOMMIT issued a same-core request during publish" >&2
    exit 1
fi

echo "PASS: TCOMMIT remained blocked through every commit phase"

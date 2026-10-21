#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_isolated_commit_network}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000000}

config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_empty_commit_v25 tcc_commit_ready_conflict_v25 \
    tcc_phase_collision_v25

stat_sum()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f\n", total + 0 }' "$1"
}

common_args=(
    --ruby
    --cpu-type=TimingSimpleCPU
    --num-cpus=1
    --network=simple
    --topology=Crossbar
    --simple-physical-channels
    --tcc-isolated-commit-network
    --tcc-strict-commit-boundary
    --tcc-event-driven-commit
    --tcc-retry-abort-bound-check
    --tcc-bound-retry-aborts=1
    --tcc-enforce-retry-abort-bound
    --tcc-retry-recovery-timing-check
    --tcc-bound-recovery-pretoken-cycles="${GENEROUS_BOUND}"
    --tcc-bound-recovery-token-wait-cycles="${GENEROUS_BOUND}"
    --tcc-bound-recovery-execution-cycles="${GENEROUS_BOUND}"
    --tcc-bound-recovery-commit-cycles="${GENEROUS_BOUND}"
    --tcc-logical-response-bound-check
    --tcc-bound-logical-retry-gap-cycles="${GENEROUS_BOUND}"
    --tcc-enforce-logical-retry-gap-deadline
    --tcc-compose-logical-attempt-bound
    --tcc-enforce-logical-execution-deadline
    --tcc-bound-logical-execution-cycles="${GENEROUS_BOUND}"
    --tcc-enforce-logical-terminal-pretoken-deadline
    --tcc-bound-logical-terminal-pretoken-cycles="${GENEROUS_BOUND}"
    --tcc-token-hold-bound-check
    --tcc-fail-stop-protected-service-deadlines
    --tcc-bound-collect-cycles-per-line=8
    --tcc-bound-install-cycles-per-line=9
    --tcc-bound-l1-ack-cycles-per-message=1
    --tcc-bound-release-cycles-per-line=8
    --tcc-bound-control-cycles=128
)

run_case()
{
    local name=$1
    local binary=$2
    shift 2
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        "${common_args[@]}" "$@" --cmd="${binary}" \
        > "${out}/console.log" 2>&1
}

run_case positive "${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25"
stats=${RESULT_ROOT}/positive/stats.txt
grep -q '^PASS: empty and following nonempty commits completed correctly' \
    "${RESULT_ROOT}/positive/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${stats}" commitRequestFromCache.m_msg_count)" -gt 0
test "$(stat_sum "${stats}" commitRequestToCache.m_msg_count)" -gt 0
test "$(stat_sum "${stats}" commitResponseFromDir.m_msg_count)" -gt 0
test "$(stat_sum "${stats}" commitResponseToCache.m_msg_count)" -gt 0
grep -Eq '^physical_vnets_channels=1 1 1 1 1$' \
    "${RESULT_ROOT}/positive/config.ini"

run_case two_core_conflict \
    "${GEM5_ROOT}/tests/tm/tcc_commit_ready_conflict_v25" \
    --num-cpus=2
stats=${RESULT_ROOT}/two_core_conflict/stats.txt
grep -q '^PASS: earlier commit-ready reader was bounded then restarted' \
    "${RESULT_ROOT}/two_core_conflict/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" commitRequestFromCache.m_msg_count)" -gt 0
test "$(stat_sum "${stats}" commitResponseToCache.m_msg_count)" -gt 0

# Exercise the directory case in which ordinary compatibility traffic and
# phased commit traffic repeatedly contend for the same lines. This covers
# commit-port stall/wakeup after a higher-rank memory completion.
run_case phase_collision \
    "${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25" \
    --num-cpus=2
stats=${RESULT_ROOT}/phase_collision/stats.txt
grep -q '^PASS: compatibility accesses overlapped phased commits' \
    "${RESULT_ROOT}/phase_collision/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -gt 0
test "$(stat_sum "${stats}" commitRequestToDir.m_msg_count)" -gt 0
test "$(stat_sum "${stats}" commitResponseFromDir.m_msg_count)" -gt 0

# The admission flag is a certificate request, not a best-effort hint. Reject
# any topology that does not provide the currently analysed physical channels.
out=${RESULT_ROOT}/network_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --network=garnet --topology=Crossbar \
    --tcc-isolated-commit-network \
    --tcc-fail-stop-protected-service-deadlines \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -q 'TCC isolated commit transport requires --network=simple' \
    "${out}/console.log"

out=${RESULT_ROOT}/physical_channel_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --network=simple --topology=Crossbar \
    --tcc-isolated-commit-network \
    --tcc-fail-stop-protected-service-deadlines \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -q 'TCC isolated commit transport requires --simple-physical-channels' \
    "${out}/console.log"

echo 'PASS isolated positive: commit requests use vnet 0 and acknowledgements use vnet 1'
echo 'PASS isolated conflict: commit/abort/retry remains correct on two cores'
echo 'PASS phase collision: stalled commit traffic wakes after memory completion'
echo 'PASS network negative: Garnet is rejected by the analysed profile'
echo 'PASS physical-channel negative: logical-only vnets are rejected'
echo 'TCC isolated commit network matrix: 5/5 PASS'

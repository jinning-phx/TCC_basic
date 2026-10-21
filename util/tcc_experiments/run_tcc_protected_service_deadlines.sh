#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_protected_service_deadlines}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000000}

config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_empty_commit_v25 tcc_transactional_rmw_v25 \
    tcc_commit_ready_conflict_v25

stat_sum()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f\n", total + 0 }' "$1"
}

common_args=(
    --ruby
    --cpu-type=TimingSimpleCPU
    --num-cpus=1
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

run_case positive "${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25" \
    --tcc-fail-stop-protected-service-deadlines \
    --tcc-bound-collect-cycles-per-line=8 \
    --tcc-bound-install-cycles-per-line=9 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=8 \
    --tcc-bound-control-cycles=128
stats=${RESULT_ROOT}/positive/stats.txt
grep -q '^PASS: empty and following nonempty commits completed correctly' \
    "${RESULT_ROOT}/positive/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${stats}" m_tcc_protected_token_deadline_arms)" -eq 2
test "$(stat_sum "${stats}" m_tcc_protected_token_deadline_completions)" -eq 2
test "$(stat_sum "${stats}" m_tcc_protected_service_phase_deadline_arms)" -eq 5
test "$(stat_sum "${stats}" m_tcc_protected_service_phase_deadline_completions)" -eq 5

# Both contexts enter the transaction path.  The earlier writer commits as
# the ordinary token owner; the conflicting reader aborts and later commits
# in serialized recovery, which is intentionally outside the ordinary bound.
run_case two_core_conflict \
    "${GEM5_ROOT}/tests/tm/tcc_commit_ready_conflict_v25" \
    --num-cpus=2 \
    --tcc-fail-stop-protected-service-deadlines \
    --tcc-bound-collect-cycles-per-line=8 \
    --tcc-bound-install-cycles-per-line=9 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=8 \
    --tcc-bound-control-cycles=128
stats=${RESULT_ROOT}/two_core_conflict/stats.txt
grep -q '^PASS: earlier commit-ready reader was bounded then restarted' \
    "${RESULT_ROOT}/two_core_conflict/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_protected_token_deadline_arms)" -eq 1
test "$(stat_sum "${stats}" m_tcc_protected_token_deadline_completions)" -eq 1

# A deliberately impossible network-service assumption must fail while the
# token owner and pending acknowledgements are still visible.  Do not use a
# rollback here: commit data may already have entered the memory hierarchy.
out=${RESULT_ROOT}/service_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    "${common_args[@]}" \
    --tcc-fail-stop-protected-service-deadlines \
    --tcc-write-set-lines=1 \
    --tcc-bound-collect-cycles-per-line=1 \
    --tcc-bound-install-cycles-per-line=1 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=1 \
    --tcc-bound-control-cycles=0 \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_transactional_rmw_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -Eq 'TCC protected (service phase|token service) deadline miss' \
    "${out}/console.log"
grep -Eq 'phase=(packet|collect|publish|release|control)' \
    "${out}/console.log"

out=${RESULT_ROOT}/configuration_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-fail-stop-protected-service-deadlines \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -q 'Protected service fail-stop deadlines require the composed' \
    "${out}/console.log"

echo 'PASS protected service: two commits, 2 token and 5 phase deadlines completed'
echo 'PASS two-core conflict: ordinary owner monitored, recovery excluded'
echo 'PASS service negative: impossible bound fails with owner phase diagnostics'
echo 'PASS configuration negative: no protected deadline without composition'
echo 'TCC protected service deadline matrix: 4/4 PASS'

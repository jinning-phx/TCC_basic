#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_retry_abort_bound}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
G_BOUND_CYCLES=${G_BOUND_CYCLES:-16}

arbiter_binary=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25
arbiter_source=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25.c
conflict_binary=${GEM5_ROOT}/tests/tm/tcc_repeat_read_conflict_v25
config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

gcc -O2 -static -pthread -I "${GEM5_ROOT}/include" \
    "${arbiter_source}" -o "${arbiter_binary}"
make -C "${GEM5_ROOT}/tests/tm" tcc_repeat_read_conflict_v25

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

run_deadline_case()
{
    local name=$1
    local retry_bound=$2
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=3 \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-enforce-release-to-grant-deadline \
        --tcc-bound-release-to-grant-cycles="${G_BOUND_CYCLES}" \
        --tcc-test-release-to-grant-delay-cycles="$((G_BOUND_CYCLES + 2))" \
        --tcc-test-release-to-grant-delay-once \
        --tcc-retry-abort-bound-check \
        --tcc-bound-retry-aborts="${retry_bound}" \
        --cmd="${arbiter_binary}" --options=3 \
        > "${out}/console.log" 2>&1
    grep -q '^PASS:' "${out}/console.log"
}

check_deadline_case()
{
    local name=$1
    local expected_violations=$2
    local stats=${RESULT_ROOT}/${name}/stats.txt

    test "$(stat_sum "${stats}" m_tm_begins)" -eq 97
    test "$(stat_sum "${stats}" m_tm_commits)" -eq 96
    test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
    test "$(stat_sum "${stats}" m_tm_conflict_aborts)" -eq 0
    test "$(stat_sum "${stats}" m_tm_deadline_aborts)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_abort_bound_checks)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_abort_bound_violations)" \
        -eq "${expected_violations}"
    test "$(stat_sum "${stats}" m_tcc_retry_abort_conflict_checks)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_abort_deadline_checks)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_max_retry_aborts_in_episode)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_commits_after_retry)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_episodes_censored)" -eq 0
}

run_conflict_case()
{
    local out=${RESULT_ROOT}/conflict_r1
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-retry-abort-bound-check \
        --tcc-bound-retry-aborts=1 \
        --cmd="${conflict_binary}" \
        > "${out}/console.log" 2>&1
    grep -q '^PASS: conflict restarted before a mixed-version reread' \
        "${out}/console.log"

    local stats=${out}/stats.txt
    test "$(stat_sum "${stats}" m_tm_begins)" -eq 3
    test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
    test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
    test "$(stat_sum "${stats}" m_tm_conflict_aborts)" -eq 1
    test "$(stat_sum "${stats}" m_tm_deadline_aborts)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_abort_bound_checks)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_abort_bound_violations)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_abort_conflict_checks)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_abort_deadline_checks)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_max_retry_aborts_in_episode)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_commits_after_retry)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_episodes_censored)" -eq 0
}

run_deadline_case deadline_r1 1
check_deadline_case deadline_r1 0
run_deadline_case deadline_r0 0
check_deadline_case deadline_r0 1
grep -q 'exceeded the configured retry-abort bound: observed 1, bound 0' \
    "${RESULT_ROOT}/deadline_r0/console.log"
run_conflict_case

printf 'PASS deadline positive: bound=1 aborts=1 violations=0 commits=96\n'
printf 'PASS deadline negative: bound=0 aborts=1 violations=1 commits=96\n'
printf 'PASS conflict positive: bound=1 aborts=1 violations=0 commits=2\n'

#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_fifo_handoff_deadline}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
G_BOUND_CYCLES=${G_BOUND_CYCLES:-16}

binary=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25
source=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25.c
config=${GEM5_ROOT}/configs/deprecated/example/se.py

gcc -O2 -static -pthread -I "${GEM5_ROOT}/include" \
    "${source}" -o "${binary}"

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

stat_max()
{
    awk -v suffix="$2" '$1 ~ suffix "$" && $2 > maximum { maximum = $2 }
        END { print maximum + 0 }' "$1"
}

run_case()
{
    local name=$1
    local delay=$2
    local cores=$3
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" \
        "${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt" \
        --debug-flags=RubySequencer -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}" \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-enforce-release-to-grant-deadline \
        --tcc-bound-release-to-grant-cycles="${G_BOUND_CYCLES}" \
        --tcc-test-release-to-grant-delay-cycles="${delay}" \
        --tcc-test-release-to-grant-delay-once \
        --cmd="${binary}" --options="${cores}" \
        > "${out}/console.log" 2>&1
    grep -q '^PASS:' "${out}/console.log"
}

boundary=boundary_equal
run_case "${boundary}" "${G_BOUND_CYCLES}" 2
boundary_stats=${RESULT_ROOT}/${boundary}/stats.txt
boundary_commits=$(stat_sum "${boundary_stats}" m_tm_commits)
boundary_aborts=$(stat_sum "${boundary_stats}" m_tm_aborts)
boundary_deadline_aborts=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_deadline_aborts)
boundary_arms=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_deadline_arms)
boundary_met=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_deadline_met_grants)
boundary_demotions=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_deadline_demotions)
boundary_cancellations=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_deadline_cancellations)
boundary_stale=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_deadline_stale_events)
boundary_activations=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_handoff_test_delay_activations)
boundary_max_g=$(stat_max "${boundary_stats}" \
    m_tcc_fifo_max_release_to_grant_cycles)
boundary_enqueues=$(stat_sum "${boundary_stats}" m_tcc_fifo_enqueues)
boundary_grants=$(stat_sum "${boundary_stats}" m_tcc_fifo_grants)
boundary_fifo_cancels=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_cancellations)

test "${boundary_commits}" -eq 64
test "${boundary_aborts}" -eq 0
test "${boundary_deadline_aborts}" -eq 0
test "${boundary_activations}" -eq 1
test "${boundary_max_g}" -eq "${G_BOUND_CYCLES}"
test "${boundary_stale}" -ge 1
test "${boundary_arms}" -eq \
    "$((boundary_met + boundary_demotions + boundary_cancellations))"
test "${boundary_enqueues}" -eq \
    "$((boundary_grants + boundary_fifo_cancels))"

expiry=expiry_restart
# Three contenders make the cancellation-to-successor handoff explicit: when
# the delayed head expires at G+1, another request is already queued and must
# inherit a fresh head-transfer segment.  A two-core run cannot guarantee that
# backlog and therefore cannot prove this path deterministically.
run_case "${expiry}" "$((G_BOUND_CYCLES + 2))" 3
expiry_stats=${RESULT_ROOT}/${expiry}/stats.txt
expiry_begins=$(stat_sum "${expiry_stats}" m_tm_begins)
expiry_commits=$(stat_sum "${expiry_stats}" m_tm_commits)
expiry_aborts=$(stat_sum "${expiry_stats}" m_tm_aborts)
expiry_conflicts=$(stat_sum "${expiry_stats}" m_tm_conflict_aborts)
expiry_general_deadlines=$(stat_sum "${expiry_stats}" m_tm_deadline_aborts)
expiry_explicit=$(stat_sum "${expiry_stats}" m_tm_explicit_aborts)
expiry_deadlines=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_aborts)
expiry_event=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_event_aborts)
expiry_sync=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_synchronous_aborts)
expiry_max=$(stat_max "${expiry_stats}" \
    m_tcc_max_fifo_handoff_deadline_abort_cycles)
expiry_transfer_arms=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_head_transfer_arms)
expiry_backoff=$(stat_sum "${expiry_stats}" m_tcc_conflict_backoff_events)
expiry_arms=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_arms)
expiry_met=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_met_grants)
expiry_demotions=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_demotions)
expiry_cancellations=$(stat_sum "${expiry_stats}" \
    m_tcc_fifo_handoff_deadline_cancellations)
expiry_enqueues=$(stat_sum "${expiry_stats}" m_tcc_fifo_enqueues)
expiry_grants=$(stat_sum "${expiry_stats}" m_tcc_fifo_grants)
expiry_fifo_cancels=$(stat_sum "${expiry_stats}" m_tcc_fifo_cancellations)

test "${expiry_begins}" -eq 97
test "${expiry_commits}" -eq 96
test "${expiry_aborts}" -eq 1
test "${expiry_conflicts}" -eq 0
test "${expiry_general_deadlines}" -eq 1
test "${expiry_explicit}" -eq 0
test "${expiry_deadlines}" -eq 1
test "${expiry_event}" -eq 1
test "${expiry_sync}" -eq 0
test "${expiry_max}" -eq "$((G_BOUND_CYCLES + 1))"
test "${expiry_transfer_arms}" -ge 1
test "${expiry_backoff}" -eq 0
test "${expiry_arms}" -eq \
    "$((expiry_met + expiry_demotions + expiry_cancellations + expiry_deadlines))"
test "${expiry_enqueues}" -eq \
    "$((expiry_grants + expiry_fifo_cancels))"
grep -q '"event":"FIFO_HANDOFF_DEADLINE_ABORT"' \
    "${RESULT_ROOT}/${expiry}/console.log"
grep -q '"event":"ABORT".*"reason":"deadline"' \
    "${RESULT_ROOT}/${expiry}/console.log"

printf 'PASS G boundary: G=%s max_gap=%s commits=%s aborts=%s stale=%s\n' \
    "${G_BOUND_CYCLES}" "${boundary_max_g}" "${boundary_commits}" \
    "${boundary_aborts}" "${boundary_stale}"
printf 'PASS G expiry: G=%s abort_edge=%s begins=%s commits=%s aborts=%s ' \
    "${G_BOUND_CYCLES}" "${expiry_max}" "${expiry_begins}" \
    "${expiry_commits}" "${expiry_aborts}"
printf 'event=%s sync=%s transfer_arms=%s\n' \
    "${expiry_event}" "${expiry_sync}" "${expiry_transfer_arms}"

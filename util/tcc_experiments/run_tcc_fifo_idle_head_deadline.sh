#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_fifo_idle_head_deadline}
RUN_TIMEOUT=${RUN_TIMEOUT:-3m}
TEST_DELAY_CYCLES=${TEST_DELAY_CYCLES:-5000}
A_BOUND_CYCLES=${A_BOUND_CYCLES:-1000}

expiry_binary=${GEM5_ROOT}/tests/tm/tcc_pretoken_partial_reprepare_v25
boundary_binary=${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25

make -C "${GEM5_ROOT}/tests/tm" \
    GEM5_ROOT="${GEM5_ROOT}" tcc_pretoken_partial_reprepare_v25 \
    tcc_empty_commit_v25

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

boundary_out=${RESULT_ROOT}/boundary_equal
mkdir -p "${boundary_out}"
timeout "${RUN_TIMEOUT}" \
    "${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt" \
    -d "${boundary_out}" \
    "${GEM5_ROOT}/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-strict-commit-boundary \
    --tcc-event-driven-commit \
    --tcc-enforce-idle-head-to-grant-deadline \
    --tcc-bound-idle-head-to-grant-cycles=1 \
    --cmd="${boundary_binary}" > "${boundary_out}/console.log" 2>&1

boundary_stats=${boundary_out}/stats.txt
grep -q '^PASS:' "${boundary_out}/console.log"
test "$(stat_sum "${boundary_stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${boundary_stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${boundary_stats}" \
    m_tcc_idle_head_deadline_arms)" -eq 2
test "$(stat_sum "${boundary_stats}" \
    m_tcc_idle_head_deadline_met_grants)" -eq 2
test "$(stat_sum "${boundary_stats}" \
    m_tcc_idle_head_deadline_aborts)" -eq 0
boundary_stale=$(stat_sum "${boundary_stats}" \
    m_tcc_idle_head_deadline_stale_events)
test "${boundary_stale}" -ge 1
boundary_latency=$(stat_max "${boundary_stats}" \
    m_tcc_fifo_max_idle_head_to_grant_cycles)
boundary_enqueues=$(stat_sum "${boundary_stats}" m_tcc_fifo_enqueues)
boundary_grants=$(stat_sum "${boundary_stats}" m_tcc_fifo_grants)
boundary_fifo_cancels=$(stat_sum "${boundary_stats}" \
    m_tcc_fifo_cancellations)
test "${boundary_latency}" -eq 1
test "${boundary_enqueues}" -eq \
    "$((boundary_grants + boundary_fifo_cancels))"
printf 'PASS idle-head boundary: latency=%s A=1 commits=2 aborts=0 stale=%s\n' \
    "${boundary_latency}" "${boundary_stale}"

out=${RESULT_ROOT}/expiry_restart
mkdir -p "${out}"

timeout "${RUN_TIMEOUT}" \
    "${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt" \
    --debug-flags=RubySequencer -d "${out}" \
    "${GEM5_ROOT}/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --tcc-strict-commit-boundary \
    --tcc-event-driven-commit \
    --tcc-token-hold-bound-check \
    --tcc-fifo-wcl-bound-check \
    --tcc-fifo-end-to-end-bound-check \
    --tcc-enforce-idle-head-to-grant-deadline \
    --tcc-bounded-commit-prepare \
    --tcc-commit-prepare-retry-budget=1 \
    --tcc-bound-collect-cycles-per-line=8 \
    --tcc-bound-install-cycles-per-line=9 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=8 \
    --tcc-bound-control-cycles=32 \
    --tcc-bound-release-to-grant-cycles=16 \
    --tcc-bound-idle-head-to-grant-cycles="${A_BOUND_CYCLES}" \
    --tcc-conflict-backoff-base-cycles=8 \
    --tcc-conflict-backoff-max-cycles=64 \
    --tcc-test-pretoken-delay-cycles="${TEST_DELAY_CYCLES}" \
    --tcc-test-pretoken-delay-once \
    --cmd="${expiry_binary}" > "${out}/console.log" 2>&1

stats=${out}/stats.txt
grep -q '^PASS:' "${out}/console.log"

begins=$(stat_sum "${stats}" m_tm_begins)
commits=$(stat_sum "${stats}" m_tm_commits)
aborts=$(stat_sum "${stats}" m_tm_aborts)
conflict_aborts=$(stat_sum "${stats}" m_tm_conflict_aborts)
general_deadline_aborts=$(stat_sum "${stats}" m_tm_deadline_aborts)
explicit_aborts=$(stat_sum "${stats}" m_tm_explicit_aborts)
arms=$(stat_sum "${stats}" m_tcc_idle_head_deadline_arms)
met=$(stat_sum "${stats}" m_tcc_idle_head_deadline_met_grants)
demotions=$(stat_sum "${stats}" m_tcc_idle_head_deadline_demotions)
cancellations=$(stat_sum "${stats}" m_tcc_idle_head_deadline_cancellations)
deadline_aborts=$(stat_sum "${stats}" m_tcc_idle_head_deadline_aborts)
event_aborts=$(stat_sum "${stats}" m_tcc_idle_head_deadline_event_aborts)
sync_aborts=$(stat_sum "${stats}" \
    m_tcc_idle_head_deadline_synchronous_aborts)
gate_activations=$(stat_sum "${stats}" \
    m_tcc_test_pretoken_delay_activations)
conflict_backoff_events=$(stat_sum "${stats}" \
    m_tcc_conflict_backoff_events)
conflict_backoff_cycles=$(stat_sum "${stats}" \
    m_tcc_conflict_backoff_cycles)
max_consecutive_conflicts=$(stat_max "${stats}" \
    m_tcc_max_consecutive_conflict_aborts)
max_expiry=$(stat_max "${stats}" \
    m_tcc_max_idle_head_deadline_abort_cycles)
e2e_violations=$(stat_sum "${stats}" m_tcc_fifo_e2e_bound_violations)
a_violations=$(stat_sum "${stats}" \
    m_tcc_idle_head_to_grant_bound_violations)
enqueues=$(stat_sum "${stats}" m_tcc_fifo_enqueues)
grants=$(stat_sum "${stats}" m_tcc_fifo_grants)
fifo_cancels=$(stat_sum "${stats}" m_tcc_fifo_cancellations)

test "${begins}" -eq 2
test "${commits}" -eq 1
test "${aborts}" -eq 1
test "${conflict_aborts}" -eq 0
test "${general_deadline_aborts}" -eq 1
test "${explicit_aborts}" -eq 0
test "${aborts}" -eq \
    "$((conflict_aborts + general_deadline_aborts + explicit_aborts))"
test "${deadline_aborts}" -eq 1
test "$((event_aborts + sync_aborts))" -eq 1
test "${gate_activations}" -eq 1
test "${conflict_backoff_events}" -eq 0
test "${conflict_backoff_cycles}" -eq 0
test "${max_consecutive_conflicts}" -eq 0
test "${max_expiry}" -gt "${A_BOUND_CYCLES}"
test "${a_violations}" -eq 0
test "${e2e_violations}" -eq 0
test "${arms}" -eq \
    "$((met + demotions + cancellations + deadline_aborts))"
test "${enqueues}" -eq "$((grants + fifo_cancels))"
grep -q '"event":"FIFO_IDLE_HEAD_DEADLINE_ABORT"' \
    "${out}/console.log"
grep -q '"event":"ABORT".*"reason":"deadline"' \
    "${out}/console.log"

printf 'PASS idle-head deadline: A=%s expiry=%s begins=%s commits=%s ' \
    "${A_BOUND_CYCLES}" "${max_expiry}" "${begins}" "${commits}"
printf 'aborts=%s event=%s sync=%s arms=%s met=%s cancellations=%s\n' \
    "${aborts}" "${event_aborts}" "${sync_aborts}" "${arms}" "${met}" \
    "${cancellations}"

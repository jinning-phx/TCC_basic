#include "mem/ruby/system/TCCSequencer.hh"

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

#include "base/logging.hh"
#include "cpu/thread_context.hh"
#include "debug/RubySequencer.hh"
#include "mem/packet.hh"
#include "mem/request.hh"
#include "mem/ruby/structures/CacheMemory.hh"
#include "mem/ruby/system/RubySystem.hh"
#include "mem/simple_mem.hh"
#include "sim/eventq.hh"
#include "sim/pseudo_inst.hh"
#include "sim/system.hh"

namespace gem5
{
namespace ruby
{

std::map<ContextID, TCCSequencer *> TCCSequencer::s_by_context;
std::map<Addr, TCCSequencer *> TCCSequencer::s_compat_rmw_owners;
namespace
{
std::set<Addr> protocolAuthoritativeLines;
std::map<const Packet*, Addr> compatibilityWriteLines;

uint64_t
checkedBoundAdd(uint64_t lhs, uint64_t rhs, const char *component)
{
    fatal_if(lhs > std::numeric_limits<uint64_t>::max() - rhs,
             "TCC static bound overflow while adding %s",
             component);
    return lhs + rhs;
}

uint64_t
checkedBoundMultiply(uint64_t lhs, uint64_t rhs, const char *component)
{
    fatal_if(lhs && rhs > std::numeric_limits<uint64_t>::max() / lhs,
             "TCC static bound overflow while multiplying %s",
             component);
    return lhs * rhs;
}
}
std::unordered_set<PacketPtr> immediateBackingStoreBypass;


TCCSequencer::TCCSequencer(const Params &p)
    : Sequencer(p),
      m_icache(p.icache), m_dcache(p.dcache),
      m_write_buffer_capacity(p.tcc_write_buffer_bytes),
      m_write_set_capacity(p.tcc_write_set_lines),
      m_commit_line_capacity(p.tcc_commit_line_capacity),
      m_read_set_capacity(p.tcc_read_set_lines),
      m_continuous_transactions(p.tcc_continuous_transactions),
      m_conflict_backoff_base_cycles(p.tcc_conflict_backoff_base_cycles),
      m_conflict_backoff_max_cycles(p.tcc_conflict_backoff_max_cycles),
      m_conflict_backoff_core_skew_cycles(
          p.tcc_conflict_backoff_core_skew_cycles),
      m_eager_conflict_abort(p.tcc_eager_conflict_abort),
      m_selective_commit_broadcast(p.tcc_selective_commit_broadcast),
      m_selective_commit_min_lines(p.tcc_selective_commit_min_lines),
      m_event_driven_commit(p.tcc_event_driven_commit),
      m_conflict_aware_commit_deferral(
          p.tcc_conflict_aware_commit_deferral),
      m_conflict_aware_commit_max_cycles(
          p.tcc_conflict_aware_commit_max_cycles),
      m_retry_priority_deferral(p.tcc_retry_priority_deferral),
      m_retry_priority_exclusive(p.tcc_retry_priority_exclusive),
      m_retry_priority_min_aborts(p.tcc_retry_priority_min_aborts),
      m_retry_priority_max_cycles(p.tcc_retry_priority_max_cycles),
      m_retry_priority_progress_margin_instructions(
          p.tcc_retry_priority_progress_margin_instructions),
      m_retry_abort_bound_check(p.tcc_retry_abort_bound_check),
      m_bound_retry_aborts(p.tcc_bound_retry_aborts),
      m_enforce_retry_abort_bound(p.tcc_enforce_retry_abort_bound),
      m_retry_recovery_timing_check(p.tcc_retry_recovery_timing_check),
      m_bound_recovery_pretoken_cycles(
          p.tcc_bound_recovery_pretoken_cycles),
      m_bound_recovery_token_wait_cycles(
          p.tcc_bound_recovery_token_wait_cycles),
      m_bound_recovery_execution_cycles(
          p.tcc_bound_recovery_execution_cycles),
      m_bound_recovery_commit_cycles(p.tcc_bound_recovery_commit_cycles),
      m_logical_response_bound_check(
          p.tcc_logical_response_bound_check),
      m_bound_logical_attempt_cycles(
          p.tcc_bound_logical_attempt_cycles),
      m_bound_logical_retry_gap_cycles(
          p.tcc_bound_logical_retry_gap_cycles),
      m_abort_drain_bound_check(p.tcc_abort_drain_bound_check),
      m_bound_ifetch_response_cycles(
          p.tcc_bound_ifetch_response_cycles),
      m_bound_data_response_cycles(
          p.tcc_bound_data_response_cycles),
      m_compose_logical_attempt_bound(
          p.tcc_compose_logical_attempt_bound),
      m_enforce_logical_execution_deadline(
          p.tcc_enforce_logical_execution_deadline),
      m_bound_logical_execution_cycles(
          p.tcc_bound_logical_execution_cycles),
      m_enforce_logical_terminal_pretoken_deadline(
          p.tcc_enforce_logical_terminal_pretoken_deadline),
      m_bound_logical_terminal_pretoken_cycles(
          p.tcc_bound_logical_terminal_pretoken_cycles),
      m_enforce_logical_retry_gap_deadline(
          p.tcc_enforce_logical_retry_gap_deadline),
      m_token_hold_bound_check(p.tcc_token_hold_bound_check),
      m_fail_stop_protected_service_deadlines(
          p.tcc_fail_stop_protected_service_deadlines),
      m_bound_collect_cycles_per_line(
          p.tcc_bound_collect_cycles_per_line),
      m_bound_install_cycles_per_line(
          p.tcc_bound_install_cycles_per_line),
      m_bound_l1_ack_cycles_per_message(
          p.tcc_bound_l1_ack_cycles_per_message),
      m_bound_release_cycles_per_line(
          p.tcc_bound_release_cycles_per_line),
      m_bound_control_cycles(p.tcc_bound_control_cycles),
      m_fifo_wcl_bound_check(p.tcc_fifo_wcl_bound_check),
      m_bound_release_to_grant_cycles(
          p.tcc_bound_release_to_grant_cycles),
      m_enforce_release_to_grant_deadline(
          p.tcc_enforce_release_to_grant_deadline),
      m_fifo_end_to_end_bound_check(
          p.tcc_fifo_end_to_end_bound_check),
      m_bound_idle_head_to_grant_cycles(
          p.tcc_bound_idle_head_to_grant_cycles),
      m_enforce_idle_head_to_grant_deadline(
          p.tcc_enforce_idle_head_to_grant_deadline),
      m_bounded_commit_prepare(p.tcc_bounded_commit_prepare),
      m_commit_prepare_retry_budget(
          p.tcc_commit_prepare_retry_budget),
      m_test_pretoken_delay_cycles(
          p.tcc_test_pretoken_delay_cycles),
      m_test_pretoken_delay_once(
          p.tcc_test_pretoken_delay_once),
      m_test_release_to_grant_delay_cycles(
          p.tcc_test_release_to_grant_delay_cycles),
      m_test_release_to_grant_delay_once(
          p.tcc_test_release_to_grant_delay_once),
      m_test_retry_gap_extra_delay_cycles(
          p.tcc_test_retry_gap_extra_delay_cycles),
      ADD_STAT(m_tm_begins, "TCC transaction begin operations"),
      ADD_STAT(m_tm_commits, "successfully committed TCC transactions"),
      ADD_STAT(m_tm_aborts, "aborted TCC transactions"),
      ADD_STAT(m_tm_conflict_aborts, "TCC aborts caused by conflicts"),
      ADD_STAT(m_tm_deadline_aborts,
               "TCC aborts caused by runtime timing deadlines"),
      ADD_STAT(m_tm_explicit_aborts, "explicit TCC aborts"),
      ADD_STAT(m_tm_restart_requests, "explicit TCC restart requests"),
      ADD_STAT(m_tm_remote_conflicts, "remote commit/read-set conflicts"),
      ADD_STAT(m_tcc_foreign_write_events,
               "completed nontransactional Ruby or SE functional writes"),
      ADD_STAT(m_tcc_foreign_write_dooms,
               "active transactions doomed by nontransactional writes"),
      ADD_STAT(m_tm_read_lines, "read-set lines accumulated at commit"),
      ADD_STAT(m_tm_write_bytes, "transactional bytes written"),
      ADD_STAT(m_tm_amo_ops, "transactional AMO operations"),
      ADD_STAT(m_tm_lr_ops, "transactional load-reserved operations"),
      ADD_STAT(m_tm_sc_ops, "successful transactional store-conditional "
                            "operations"),
      ADD_STAT(m_tm_max_read_set_lines, "maximum live TCC read-set size"),
      ADD_STAT(m_tm_max_write_buffer_bytes,
               "maximum live private write-buffer size"),
      ADD_STAT(m_tm_max_write_set_lines,
               "maximum live TCC write-set size in cache lines"),
      ADD_STAT(m_tm_commit_wait_cycles, "cycles waiting to commit"),
      ADD_STAT(m_tm_max_commit_wait_cycles,
               "maximum cycles one transaction waited to commit"),
      ADD_STAT(m_tm_commit_wait_transactions,
               "transactions that entered commit wait"),
      ADD_STAT(m_tm_commit_wait_distribution,
               "fixed-bin distribution of cycles waiting to commit"),
      ADD_STAT(m_tcc_commit_service_wait_cycles,
               "cycles in ready-to-finish commit service segments"),
      ADD_STAT(m_tcc_max_commit_service_wait_cycles,
               "maximum ready-to-finish commit service segment"),
      ADD_STAT(m_tcc_commit_service_wait_transactions,
               "ready-to-finish commit service segments"),
      ADD_STAT(m_tcc_commit_retries, "failed commit-token attempts"),
      ADD_STAT(m_tcc_commit_grants, "commit-token grants"),
      ADD_STAT(m_tcc_commit_packets, "transaction commit packets"),
      ADD_STAT(m_tcc_commit_packet_lines, "line addresses in commit packets"),
      ADD_STAT(m_tcc_commit_packet_bytes, "modeled commit packet bytes"),
      ADD_STAT(m_tcc_commit_data_messages,
               "complete cache lines sent for private commit collection"),
      ADD_STAT(m_tcc_commit_data_bytes,
               "bytes carried by explicit commit-data messages"),
      ADD_STAT(m_tcc_commit_data_acks,
               "directory commit-data collection acknowledgements"),
      ADD_STAT(m_tcc_commit_install_acks,
               "directory commit-data installation acknowledgements"),
      ADD_STAT(m_tcc_commit_publish_acks,
               "L1 commit publication acknowledgements"),
      ADD_STAT(m_tcc_commit_release_acks,
               "directory atomic-release acknowledgements"),
      ADD_STAT(m_tcc_commit_data_wait_cycles,
               "cycles waiting for commit-data collection"),
      ADD_STAT(m_tcc_commit_publish_wait_cycles,
               "cycles waiting for install and L1 publication"),
      ADD_STAT(m_tcc_commit_release_wait_cycles,
               "cycles waiting for atomic line release"),
      ADD_STAT(m_tcc_commit_install_wait_cycles,
               "cycles until all directory install acknowledgements arrive"),
      ADD_STAT(m_tcc_commit_install_wait_transactions,
               "publish phases with directory install acknowledgements"),
      ADD_STAT(m_tcc_max_commit_install_wait_cycles,
               "maximum directory install acknowledgement tail in cycles"),
      ADD_STAT(m_tcc_commit_l1_publish_wait_cycles,
               "cycles until all multicast L1 publish acknowledgements arrive"),
      ADD_STAT(m_tcc_commit_l1_publish_wait_transactions,
               "publish phases measured for multicast L1 acknowledgements"),
      ADD_STAT(m_tcc_max_commit_l1_publish_wait_cycles,
               "maximum multicast L1 acknowledgement tail in cycles"),
      ADD_STAT(m_tcc_max_commit_install_acks_per_transaction,
               "maximum directory install acknowledgements in one publish"),
      ADD_STAT(m_tcc_max_commit_publish_acks_per_transaction,
               "maximum multicast L1 acknowledgements in one publish"),
      ADD_STAT(m_tcc_publish_install_tail_transactions,
               "publish phases whose directory install path completed last"),
      ADD_STAT(m_tcc_publish_l1_tail_transactions,
               "publish phases whose multicast L1 path completed last"),
      ADD_STAT(m_tcc_publish_tied_tail_transactions,
               "publish phases whose two acknowledgement paths tied"),
      ADD_STAT(m_tcc_observed_commits, "remote commit lines observed"),
      ADD_STAT(m_tcc_read_overflows, "read-set capacity overflows"),
      ADD_STAT(m_tcc_write_overflows,
               "write-byte or write-line capacity overflows"),
      ADD_STAT(m_tcc_write_byte_overflows,
               "private write-buffer byte-capacity overflows"),
      ADD_STAT(m_tcc_write_line_overflows,
               "distinct write-set line-capacity overflows"),
      ADD_STAT(m_tcc_oversize_commit_packets,
               "commits exceeding the configured non-overflow line bound"),
      ADD_STAT(m_tcc_overflow_serialized_transactions,
               "transactions serialized after capacity or I/O pseudo-overflow"),
      ADD_STAT(m_tcc_io_serialized_transactions,
               "transactions granted commit permission before an SE syscall"),
      ADD_STAT(m_tcc_order_waits, "ordered-transaction commit waits"),
      ADD_STAT(m_tcc_timestamp_order_waits,
               "commit attempts waiting for an older transaction timestamp"),
      ADD_STAT(m_tcc_timestamp_wait_cycles,
               "cycles blocked by older transaction timestamps"),
      ADD_STAT(m_tcc_timestamp_wait_transactions,
               "transactions blocked by older transaction timestamps"),
      ADD_STAT(m_tcc_timestamp_max_wait_cycles,
               "maximum cycles blocked by an older transaction timestamp"),
      ADD_STAT(m_tcc_network_waits, "commit packet transmission waits"),
      ADD_STAT(m_tcc_network_blocked_requests,
               "CPU data requests blocked by another overflow network hold"),
      ADD_STAT(m_tcc_compat_write_token_stalls,
               "nontransactional writes deferred because the commit-token "
               "holder read the same line"),
      ADD_STAT(m_tcc_write_through_bytes,
               "overflow bytes acknowledged by the Ruby Directory memory path"),
      ADD_STAT(m_tcc_write_through_acks,
               "Directory memory acknowledgements for overflow writes"),
      ADD_STAT(m_tcc_write_through_stalls,
               "overflow requests stalled until older Ruby requests drain"),
      ADD_STAT(m_tcc_commit_data_source_waits,
               "pre-token retries waiting for a stable Ruby commit-data "
               "snapshot"),
      ADD_STAT(m_tcc_commit_prepare_owner_busy_waits,
               "commit-data preparation retries while another owner holds "
               "the commit path"),
      ADD_STAT(m_tcc_commit_prepare_line_source_waits,
               "commit-data preparation retries because a baseline line "
               "was unavailable or changed during its read"),
      ADD_STAT(m_tcc_commit_prepare_snapshot_races,
               "commit-data preparation retries because the global or "
               "per-line snapshot changed during the build"),
      ADD_STAT(m_tcc_commit_prepare_owner_event_suspends,
               "commit-data preparation suspensions awaiting commit-path "
               "release notification"),
      ADD_STAT(m_tcc_commit_prepare_poll_fallbacks,
               "commit-data preparation failures using one-cycle polling "
               "fallback"),
      ADD_STAT(m_tcc_commit_data_prepare_wait_cycles,
               "cycles waiting to prepare commit data before token request"),
      ADD_STAT(m_tcc_commit_data_prepare_wait_transactions,
               "pre-token commit-data preparation wait segments"),
      ADD_STAT(m_tcc_max_commit_data_prepare_wait_cycles,
               "maximum pre-token commit-data preparation wait"),
      ADD_STAT(m_tcc_commit_data_reprepares,
               "prepared commit snapshots rebuilt after version changes"),
      ADD_STAT(m_tcc_commit_prepare_failures,
               "failed commit-data preparation attempts, including stale "
               "prepared snapshots"),
      ADD_STAT(m_tcc_max_commit_prepare_failures_per_transaction,
               "maximum failed commit-data preparation attempts observed "
               "in one transaction attempt"),
      ADD_STAT(m_tcc_commit_prepare_budget_aborts,
               "transactions aborted after exhausting the configured "
               "commit-data preparation retry budget"),
      ADD_STAT(m_tcc_test_pretoken_delay_activations,
               "verification-only pauses after FIFO admission and snapshot "
               "preparation but before token acquisition"),
      ADD_STAT(m_tcc_continuous_begins,
               "automatic begins after continuous commits"),
      ADD_STAT(m_tcc_conflict_backoff_events,
               "conflict aborts delayed before retry"),
      ADD_STAT(m_tcc_conflict_backoff_cycles,
               "cycles intentionally delayed after conflict aborts"),
      ADD_STAT(m_tcc_max_consecutive_conflict_aborts,
               "maximum consecutive conflict aborts on one core"),
      ADD_STAT(m_tcc_eager_conflict_aborts,
               "remote conflicts that triggered an immediate restart"),
      ADD_STAT(m_tcc_commit_recipients,
               "actual L1 recipients of commit-line multicasts"),
      ADD_STAT(m_tcc_commit_recipients_saved,
               "L1 commit recipients removed by selective multicast"),
      ADD_STAT(m_tcc_commit_lines_without_recipients,
               "commit lines requiring no remote invalidation"),
      ADD_STAT(m_tcc_selective_commit_packets,
               "commit packets using selective propagation"),
      ADD_STAT(m_tcc_selective_commit_lines,
               "commit lines using selective propagation"),
      ADD_STAT(m_tcc_selective_fallback_packets,
               "commit packets below the selective propagation threshold"),
      ADD_STAT(m_tcc_commit_suspends,
               "commit attempts suspended for event-driven wakeup"),
      ADD_STAT(m_tcc_commit_wakeups,
               "event-driven commit waiters woken by state changes"),
      ADD_STAT(m_tcc_event_commit_completions,
               "transactions completed directly by commit wake events"),
      ADD_STAT(m_tcc_control_data_source_to_collect_cycles,
               "control cycles from data-source retry to collect retry "
               "across all transaction attempts"),
      ADD_STAT(m_tcc_control_data_source_to_collect_transitions,
               "data-source retry to collect control transitions across all "
               "transaction attempts"),
      ADD_STAT(m_tcc_control_max_data_source_to_collect_cycles,
               "maximum data-source retry to collect control gap"),
      ADD_STAT(m_tcc_control_collect_to_publish_cycles,
               "control cycles from final collect ACK to publish issue "
               "across all transaction attempts"),
      ADD_STAT(m_tcc_control_collect_to_publish_transitions,
               "final collect ACK to publish issue transitions across all "
               "transaction attempts"),
      ADD_STAT(m_tcc_control_max_collect_to_publish_cycles,
               "maximum final collect ACK to publish issue gap"),
      ADD_STAT(m_tcc_control_publish_to_release_cycles,
               "control cycles from final publish ACK to release issue "
               "across all transaction attempts"),
      ADD_STAT(m_tcc_control_publish_to_release_transitions,
               "final publish ACK to release issue transitions across all "
               "transaction attempts"),
      ADD_STAT(m_tcc_control_max_publish_to_release_cycles,
               "maximum final publish ACK to release issue gap"),
      ADD_STAT(m_tcc_control_release_to_finish_cycles,
               "control cycles from final release ACK to commit finish "
               "across all transaction attempts"),
      ADD_STAT(m_tcc_control_release_to_finish_transitions,
               "final release ACK to commit finish transitions across all "
               "transaction attempts"),
      ADD_STAT(m_tcc_control_max_release_to_finish_cycles,
               "maximum final release ACK to commit finish gap"),
      ADD_STAT(m_tcc_checked_control_attributed_cycles,
               "checked residual control cycles attributed to transitions"),
      ADD_STAT(m_tcc_checked_control_unattributed_cycles,
               "checked residual control cycles not attributed to transitions"),
      ADD_STAT(m_tcc_max_checked_control_attributed_cycles,
               "maximum attributed residual control cycles per commit"),
      ADD_STAT(m_tcc_max_checked_control_unattributed_cycles,
               "maximum unattributed residual control cycles per commit"),
      ADD_STAT(m_tcc_control_accounting_checks,
               "successful token holds with control-gap accounting"),
      ADD_STAT(m_tcc_conflict_commit_deferral_checks,
               "commit attempts deferred for an earlier commit-ready reader"),
      ADD_STAT(m_tcc_conflict_commit_deferred_transactions,
               "transactions deferred for a commit-ready conflicting reader"),
      ADD_STAT(m_tcc_conflict_commit_deferral_cycles,
               "cycles deferred for commit-ready conflicting readers"),
      ADD_STAT(m_tcc_conflict_commit_deferral_overrides,
                "deferrals released at the configured progress bound"),
      ADD_STAT(m_tcc_retry_priority_deferral_checks,
               "commit attempts deferred for a protected conflicting retry"),
      ADD_STAT(m_tcc_retry_priority_deferred_transactions,
               "transactions deferred for a protected retry transaction"),
      ADD_STAT(m_tcc_retry_priority_deferral_cycles,
               "cycles deferred for protected retry transactions"),
      ADD_STAT(m_tcc_retry_priority_deferral_overrides,
               "retry-priority deferrals released at the progress bound"),
      ADD_STAT(m_tcc_retry_priority_exclusive_blocks,
               "bounded retry-priority deferrals using exclusive protection"),
      ADD_STAT(m_tcc_retry_priority_blocker_switches,
               "changes in the retry-priority transaction blocking a commit"),
      ADD_STAT(m_tcc_retry_priority_max_deferral_cycles,
               "maximum bounded retry-priority deferral in cycles"),
      ADD_STAT(m_tcc_retry_priority_max_blocker_context,
               "context responsible for the maximum retry-priority deferral"),
      ADD_STAT(m_tcc_retry_priority_max_blocker_transaction,
               "transaction responsible for the maximum retry-priority deferral"),
      ADD_STAT(m_tcc_configured_retry_abort_bound,
               "configured restartable-abort bound per logical transaction"),
      ADD_STAT(m_tcc_retry_abort_bound_checks,
               "restartable aborts checked against the logical retry bound"),
      ADD_STAT(m_tcc_retry_abort_bound_violations,
               "logical transactions first exceeding the retry-abort bound"),
      ADD_STAT(m_tcc_retry_abort_conflict_checks,
               "conflict aborts checked against the logical retry bound"),
      ADD_STAT(m_tcc_retry_abort_deadline_checks,
               "deadline aborts checked against the logical retry bound"),
      ADD_STAT(m_tcc_max_retry_aborts_in_episode,
               "maximum restartable aborts observed in one logical transaction"),
      ADD_STAT(m_tcc_commits_after_retry,
               "logical transactions committed after at least one retry"),
      ADD_STAT(m_tcc_retry_episodes_censored,
               "retry episodes censored by an explicit abort/restart request"),
      ADD_STAT(m_tcc_retry_bound_recovery_activations,
               "transaction attempts escalated to serialized recovery"),
      ADD_STAT(m_tcc_retry_bound_recovery_acquisitions,
               "serialized recovery attempts that acquired the token early"),
      ADD_STAT(m_tcc_retry_bound_recovery_acquire_stalls,
               "data requests stalled while recovery waited for the token"),
      ADD_STAT(m_tcc_retry_bound_recovery_commits,
               "serialized recovery attempts that committed"),
      ADD_STAT(m_tcc_retry_bound_recovery_aborts,
               "serialized recovery attempts that aborted"),
      ADD_STAT(m_tcc_retry_bound_recovery_post_acquire_aborts,
               "serialized recovery aborts after early token acquisition"),
      ADD_STAT(m_tcc_retry_recovery_pretoken_cycles,
               "recovery cycles from TSTART to first early-token request"),
      ADD_STAT(m_tcc_max_retry_recovery_pretoken_cycles,
               "maximum recovery TSTART-to-token-request cycles"),
      ADD_STAT(m_tcc_retry_recovery_token_wait_cycles,
               "recovery cycles waiting for the early commit token"),
      ADD_STAT(m_tcc_max_retry_recovery_token_wait_cycles,
               "maximum recovery early-token arbitration wait"),
      ADD_STAT(m_tcc_retry_recovery_execution_cycles,
               "recovery cycles from early-token grant to first TCOMMIT"),
      ADD_STAT(m_tcc_max_retry_recovery_execution_cycles,
               "maximum recovery execution while holding the token"),
      ADD_STAT(m_tcc_retry_recovery_commit_cycles,
               "recovery cycles from first TCOMMIT to terminal completion"),
      ADD_STAT(m_tcc_max_retry_recovery_commit_cycles,
               "maximum recovery commit-service phase"),
      ADD_STAT(m_tcc_retry_recovery_total_cycles,
               "recovery cycles from TSTART to terminal completion"),
      ADD_STAT(m_tcc_max_retry_recovery_total_cycles,
               "maximum recovery TSTART-to-terminal latency"),
      ADD_STAT(m_tcc_retry_recovery_timing_samples,
               "committed early-token recoveries with a complete phase sample"),
      ADD_STAT(m_tcc_retry_recovery_timing_abort_exclusions,
               "recovery timing samples excluded because the attempt aborted"),
      ADD_STAT(m_tcc_retry_recovery_no_early_token_exclusions,
               "recovery timing samples excluded without early token ownership"),
      ADD_STAT(m_tcc_retry_recovery_phase_accounting_checks,
               "recovery samples checked for exact phase decomposition"),
      ADD_STAT(m_tcc_retry_recovery_phase_accounting_violations,
               "recovery samples whose phase sum differed from total time"),
      ADD_STAT(m_tcc_configured_recovery_pretoken_bound_cycles,
               "configured recovery TSTART-to-token-request bound"),
      ADD_STAT(m_tcc_configured_recovery_token_wait_bound_cycles,
               "configured recovery early-token wait bound"),
      ADD_STAT(m_tcc_configured_recovery_execution_bound_cycles,
               "configured recovery token-protected execution bound"),
      ADD_STAT(m_tcc_configured_recovery_commit_bound_cycles,
               "configured recovery commit-service bound"),
      ADD_STAT(m_tcc_configured_recovery_total_bound_cycles,
               "sum of the four configured recovery phase bounds"),
      ADD_STAT(m_tcc_retry_recovery_phase_bound_checks,
               "individual recovery phases checked against configured bounds"),
      ADD_STAT(m_tcc_retry_recovery_phase_bound_violations,
               "individual recovery phases exceeding configured bounds"),
      ADD_STAT(m_tcc_retry_recovery_pretoken_bound_violations,
               "recovery pre-token phases exceeding their bound"),
      ADD_STAT(m_tcc_retry_recovery_token_wait_bound_violations,
               "recovery token-wait phases exceeding their bound"),
      ADD_STAT(m_tcc_retry_recovery_execution_bound_violations,
               "recovery protected-execution phases exceeding their bound"),
      ADD_STAT(m_tcc_retry_recovery_commit_bound_violations,
               "recovery commit-service phases exceeding their bound"),
      ADD_STAT(m_tcc_retry_recovery_total_bound_checks,
               "complete recoveries checked against the summed bound"),
      ADD_STAT(m_tcc_retry_recovery_total_bound_violations,
               "complete recoveries exceeding the summed bound"),
      ADD_STAT(m_tcc_configured_logical_attempt_bound_cycles,
               "configured bound for each ordinary transaction attempt"),
      ADD_STAT(m_tcc_configured_logical_terminal_posttoken_bound_cycles,
               "derived token-grant-to-terminal ordinary-attempt bound"),
      ADD_STAT(m_tcc_logical_attempt_bound_compositions,
               "ordinary-attempt bound compositions from three phases"),
      ADD_STAT(m_tcc_configured_logical_retry_gap_bound_cycles,
               "configured abort-to-restart gap bound"),
      ADD_STAT(m_tcc_configured_ifetch_response_bound_cycles,
               "configured abort-time instruction-response drain bound"),
      ADD_STAT(m_tcc_configured_data_response_bound_cycles,
               "configured abort-time data-response drain bound"),
      ADD_STAT(m_tcc_configured_logical_response_bound_cycles,
               "configured complete logical-transaction response bound"),
      ADD_STAT(m_tcc_logical_response_samples,
               "complete logical-transaction response-time samples"),
      ADD_STAT(m_tcc_logical_response_recovery_samples,
               "logical responses ending in serialized recovery"),
      ADD_STAT(m_tcc_logical_response_ordinary_samples,
               "logical responses committing before serialized recovery"),
      ADD_STAT(m_tcc_logical_response_censored,
               "logical timing episodes ended by explicit abort or restart"),
      ADD_STAT(m_tcc_logical_response_retry_bound_exclusions,
               "logical responses excluded after exceeding the retry bound"),
      ADD_STAT(m_tcc_logical_response_recovery_abort_exclusions,
               "logical responses excluded after a serialized recovery abort"),
      ADD_STAT(m_tcc_logical_response_cycles,
               "cycles from first TSTART to final logical commit"),
      ADD_STAT(m_tcc_max_logical_response_cycles,
               "maximum first-TSTART-to-final-commit latency"),
      ADD_STAT(m_tcc_logical_attempt_cycles,
               "cycles in ordinary attempts checked by the logical bound"),
      ADD_STAT(m_tcc_max_logical_attempt_cycles,
               "maximum checked ordinary-attempt latency"),
      ADD_STAT(m_tcc_logical_attempt_bound_checks,
               "ordinary attempts checked against their configured bound"),
      ADD_STAT(m_tcc_logical_attempt_bound_violations,
               "ordinary attempts exceeding their configured bound"),
      ADD_STAT(m_tcc_configured_logical_execution_bound_cycles,
               "configured ordinary TSTART-to-first-TCOMMIT deadline"),
      ADD_STAT(m_tcc_logical_execution_deadline_arms,
               "ordinary attempts protected by an execution deadline"),
      ADD_STAT(m_tcc_logical_execution_deadline_met_commits,
               "first TCOMMIT requests reaching the execution deadline "
               "on time"),
      ADD_STAT(m_tcc_logical_execution_deadline_cancellations,
               "execution deadlines cancelled by another early terminal"),
      ADD_STAT(m_tcc_logical_execution_deadline_aborts,
               "ordinary attempts aborted after exceeding execution budget"),
      ADD_STAT(m_tcc_logical_execution_deadline_event_aborts,
               "execution deadline aborts initiated by the watchdog event"),
      ADD_STAT(m_tcc_logical_execution_deadline_synchronous_aborts,
               "execution deadline aborts detected at TCOMMIT or abort"),
      ADD_STAT(m_tcc_logical_execution_deadline_stale_events,
               "execution deadline events retired before they fired"),
      ADD_STAT(m_tcc_logical_execution_deadline_recovery_exclusions,
               "serialized recovery attempts excluded from ordinary "
               "execution deadlines"),
      ADD_STAT(m_tcc_max_logical_execution_deadline_abort_cycles,
               "maximum elapsed execution cycles at a deadline abort"),
      ADD_STAT(m_tcc_configured_logical_terminal_pretoken_bound_cycles,
               "configured ordinary first-TCOMMIT-to-token deadline"),
      ADD_STAT(m_tcc_logical_terminal_pretoken_deadline_arms,
               "ordinary attempts protected by a pre-token terminal "
               "deadline"),
      ADD_STAT(m_tcc_logical_terminal_pretoken_deadline_met_grants,
               "commit-token grants reaching the pre-token terminal "
               "deadline on time"),
      ADD_STAT(m_tcc_logical_terminal_pretoken_deadline_cancellations,
               "pre-token terminal deadlines cancelled by another early "
               "terminal"),
      ADD_STAT(m_tcc_logical_terminal_pretoken_deadline_aborts,
               "ordinary attempts aborted after exceeding their pre-token "
               "terminal budget"),
      ADD_STAT(m_tcc_logical_terminal_pretoken_deadline_event_aborts,
               "pre-token terminal deadline aborts initiated by the "
               "watchdog event"),
      ADD_STAT(
          m_tcc_logical_terminal_pretoken_deadline_synchronous_aborts,
          "pre-token terminal deadline aborts detected synchronously"),
      ADD_STAT(m_tcc_logical_terminal_pretoken_deadline_stale_events,
               "pre-token terminal deadline events retired before firing"),
      ADD_STAT(
          m_tcc_logical_terminal_pretoken_deadline_recovery_exclusions,
          "serialized recovery attempts excluded from ordinary pre-token "
          "terminal deadlines"),
      ADD_STAT(
          m_tcc_logical_terminal_pretoken_deadline_preacquired_exclusions,
          "ordinary overflow attempts already holding the token at first "
          "TCOMMIT"),
      ADD_STAT(
          m_tcc_max_logical_terminal_pretoken_deadline_abort_cycles,
          "maximum first-TCOMMIT-to-abort cycles at a pre-token deadline"),
      ADD_STAT(m_tcc_logical_attempt_phase_samples,
               "ordinary attempts with execution/terminal decomposition"),
      ADD_STAT(m_tcc_logical_attempt_execution_cycles,
               "ordinary-attempt cycles from TSTART to first TCOMMIT or "
               "pre-TCOMMIT abort"),
      ADD_STAT(m_tcc_max_logical_attempt_execution_cycles,
               "maximum ordinary-attempt execution component"),
      ADD_STAT(m_tcc_logical_attempt_terminal_cycles,
               "ordinary-attempt cycles from first TCOMMIT to terminal"),
      ADD_STAT(m_tcc_max_logical_attempt_terminal_cycles,
               "maximum ordinary-attempt terminal-control component"),
      ADD_STAT(m_tcc_logical_attempt_terminal_pretoken_cycles,
               "ordinary-attempt cycles from first TCOMMIT to token grant"),
      ADD_STAT(m_tcc_max_logical_attempt_terminal_pretoken_cycles,
               "maximum ordinary-attempt pre-token terminal component"),
      ADD_STAT(m_tcc_logical_attempt_terminal_posttoken_cycles,
               "ordinary-attempt cycles from token grant to terminal"),
      ADD_STAT(m_tcc_max_logical_attempt_terminal_posttoken_cycles,
               "maximum ordinary-attempt post-token terminal component"),
      ADD_STAT(m_tcc_logical_attempt_terminal_split_checks,
               "ordinary attempts checked for pre-token plus post-token "
               "terminal accounting"),
      ADD_STAT(m_tcc_logical_attempt_terminal_split_violations,
               "ordinary attempts whose terminal split differed from the "
               "terminal phase"),
      ADD_STAT(m_tcc_logical_attempt_posttoken_bound_checks,
               "ordinary committed post-token phases checked against the "
               "protected service bound"),
      ADD_STAT(m_tcc_logical_attempt_posttoken_bound_violations,
               "ordinary committed post-token phases exceeding the protected "
               "service bound"),
      ADD_STAT(m_tcc_logical_attempt_posttoken_bound_overflow_exclusions,
               "overflow-serialized post-token phases excluded because their "
               "write sets exceed the configured capacity"),
      ADD_STAT(m_tcc_logical_attempt_phase_accounting_checks,
               "ordinary attempts checked for execution plus terminal "
               "accounting"),
      ADD_STAT(m_tcc_logical_attempt_phase_accounting_violations,
               "ordinary attempts whose phase sum differed from total"),
      ADD_STAT(m_tcc_logical_attempt_commit_terminals,
               "ordinary attempts ending in commit"),
      ADD_STAT(m_tcc_logical_attempt_abort_before_commit,
               "ordinary attempts aborted before their first TCOMMIT"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_conflict,
               "ordinary aborts attributed to a TCC conflict/violation"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_outstanding,
               "ordinary aborts attributed to outstanding Ruby requests"),
      ADD_STAT(m_tcc_logical_attempt_blocked_in_execution,
               "ordinary non-conflict aborts occurring before TCOMMIT"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_timestamp,
               "ordinary aborts while waiting for timestamp order"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_conflict_deferral,
               "ordinary aborts during conflict-aware commit deferral"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_retry_priority,
               "ordinary aborts during retry-priority deferral"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_arbitration,
               "ordinary aborts while queued for or waiting on commit token"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_data_source,
               "ordinary aborts while preparing private commit data"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_packet_network,
               "ordinary aborts while waiting for commit packet/network"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_deadline_other,
               "ordinary deadline aborts without a narrower live blocker"),
      ADD_STAT(m_tcc_logical_attempt_blocked_by_terminal_other,
               "ordinary post-TCOMMIT aborts without a classified blocker"),
      ADD_STAT(m_tcc_max_logical_attempt_terminal_blocker_class,
               "blocker class for maximum terminal phase: 0 none/commit, "
               "1 conflict, 2 outstanding, 3 execution, 4 timestamp, "
               "5 conflict-deferral, 6 retry-priority, 7 arbitration, "
               "8 data-source, 9 packet/network, 10 other-deadline, "
               "11 other-terminal"),
      ADD_STAT(m_tcc_max_logical_attempt_terminal_blocker_context_plus_one,
               "blocking context plus one for maximum terminal phase; zero "
               "means unavailable"),
      ADD_STAT(m_tcc_max_logical_attempt_terminal_blocker_transaction,
               "blocking transaction serial for maximum terminal phase"),
      ADD_STAT(m_tcc_logical_retry_gap_cycles,
               "cycles from restartable aborts to subsequent TSTARTs"),
      ADD_STAT(m_tcc_max_logical_retry_gap_cycles,
               "maximum checked abort-to-restart gap"),
      ADD_STAT(m_tcc_logical_retry_gap_bound_checks,
               "restart gaps checked against their configured bound"),
      ADD_STAT(m_tcc_logical_retry_gap_bound_violations,
               "restart gaps exceeding their configured bound"),
      ADD_STAT(m_tcc_logical_retry_gap_deadline_arms,
               "restartable aborts protected by a runtime retry-gap deadline"),
      ADD_STAT(m_tcc_logical_retry_gap_deadline_met_restarts,
               "restarts completing no later than the retry-gap deadline"),
      ADD_STAT(m_tcc_logical_retry_gap_deadline_misses,
               "abort-to-TSTART intervals crossing the runtime deadline"),
      ADD_STAT(m_tcc_logical_retry_gap_deadline_event_misses,
               "retry-gap deadline misses detected by the independent event"),
      ADD_STAT(m_tcc_logical_retry_gap_deadline_synchronous_misses,
               "retry-gap deadline misses first detected at TSTART"),
      ADD_STAT(m_tcc_logical_retry_gap_deadline_stale_events,
               "deadline events invalidated by an on-time restart"),
      ADD_STAT(m_tcc_logical_retry_gap_backoff_clamps,
               "restart backoffs clamped to the logical retry-gap bound"),
      ADD_STAT(m_tcc_logical_retry_gap_dispatch_cycles,
               "cycles from restartable abort to restart-event scheduling"),
      ADD_STAT(m_tcc_max_logical_retry_gap_dispatch_cycles,
               "maximum abort-to-restart-event scheduling latency"),
      ADD_STAT(m_tcc_logical_retry_gap_scheduled_cycles,
               "cycles from restart-event scheduling to its first firing"),
      ADD_STAT(m_tcc_max_logical_retry_gap_scheduled_cycles,
               "maximum scheduled backoff/event-wakeup latency"),
      ADD_STAT(m_tcc_logical_retry_gap_suspend_cycles,
               "cycles from first restart event to CPU safe suspension"),
      ADD_STAT(m_tcc_max_logical_retry_gap_suspend_cycles,
               "maximum CPU safe-suspension drain latency"),
      ADD_STAT(m_tcc_logical_retry_gap_sequencer_wait_cycles,
               "cycles from CPU suspension to successful sequencer restart"),
      ADD_STAT(m_tcc_max_logical_retry_gap_sequencer_wait_cycles,
               "maximum suspended wait for a successful sequencer restart"),
      ADD_STAT(m_tcc_logical_retry_gap_phase_accounting_checks,
               "retry gaps checked against the four CPU/event phases"),
      ADD_STAT(m_tcc_logical_retry_gap_phase_accounting_violations,
               "retry gaps whose four phase intervals did not sum exactly"),
      ADD_STAT(m_tcc_retry_suspend_classification_checks,
               "safe-suspension intervals checked against sampled CPU "
               "microstates"),
      ADD_STAT(m_tcc_retry_suspend_classification_violations,
               "safe-suspension intervals not fully classified by CPU "
               "microstate"),
      ADD_STAT(m_tcc_retry_suspend_running_cycles,
               "safe-suspension cycles sampled while CPU status was running"),
      ADD_STAT(m_tcc_retry_suspend_fault_cycles,
               "safe-suspension cycles waiting for fault retirement"),
      ADD_STAT(m_tcc_retry_suspend_translation_cycles,
               "safe-suspension cycles waiting for ITB/DTB translation"),
      ADD_STAT(m_tcc_retry_suspend_icache_retry_cycles,
               "safe-suspension cycles waiting to retry an instruction "
               "request"),
      ADD_STAT(m_tcc_retry_suspend_icache_response_cycles,
               "safe-suspension cycles waiting for instruction response or "
               "switch"),
      ADD_STAT(m_tcc_retry_suspend_dcache_retry_cycles,
               "safe-suspension cycles waiting to retry a data request"),
      ADD_STAT(m_tcc_retry_suspend_dcache_response_cycles,
               "safe-suspension cycles waiting for data response or switch"),
      ADD_STAT(m_tcc_retry_suspend_idle_other_cycles,
               "safe-suspension cycles sampled in idle or unclassified CPU "
               "state"),
      ADD_STAT(m_tcc_abort_ifetch_response_bound_checks,
               "abort-time instruction-response drain intervals checked"),
      ADD_STAT(m_tcc_abort_ifetch_response_bound_violations,
               "abort-time instruction-response drains exceeding bound"),
      ADD_STAT(m_tcc_max_abort_ifetch_response_cycles,
               "maximum abort-time instruction-response drain interval"),
      ADD_STAT(m_tcc_abort_data_response_bound_checks,
               "abort-time data-response drain intervals checked"),
      ADD_STAT(m_tcc_abort_data_response_bound_violations,
               "abort-time data-response drains exceeding bound"),
      ADD_STAT(m_tcc_max_abort_data_response_cycles,
               "maximum abort-time data-response drain interval"),
      ADD_STAT(m_tcc_abort_drain_uncovered_gaps,
               "safe-suspension gaps containing a state outside I/D "
               "response contracts"),
      ADD_STAT(m_tcc_abort_drain_uncovered_cycles,
               "safe-suspension cycles outside I/D response contracts"),
      ADD_STAT(m_tcc_test_retry_gap_delay_activations,
               "verification-only retry-gap delay injections"),
      ADD_STAT(m_tcc_logical_response_accounting_checks,
               "logical responses checked for exact interval accounting"),
      ADD_STAT(m_tcc_logical_response_accounting_violations,
               "logical responses whose interval sum differed from total"),
      ADD_STAT(m_tcc_logical_response_bound_checks,
               "eligible logical responses checked against the static bound"),
      ADD_STAT(m_tcc_logical_response_bound_violations,
               "eligible logical responses exceeding the static bound"),
      ADD_STAT(m_tcc_fifo_e2e_bound_retry_recovery_exclusions,
               "FIFO end-to-end checks excluded by retry recovery"),
      ADD_STAT(m_tcc_fifo_wcl_bound_retry_recovery_exclusions,
               "FIFO WCL checks excluded by retry recovery"),
      ADD_STAT(m_tcc_token_hold_bound_retry_recovery_exclusions,
               "token-hold checks excluded by retry recovery"),
      ADD_STAT(m_tcc_execution_cycles,
               "cycles from TSTART to first TCOMMIT attempt or abort"),
      ADD_STAT(m_tcc_max_execution_cycles,
               "maximum transaction execution phase in cycles"),
      ADD_STAT(m_tcc_execution_attempts,
               "transaction attempts with a completed execution phase"),
      ADD_STAT(m_tcc_token_wait_cycles,
               "cycles spent in commit-token arbitration"),
      ADD_STAT(m_tcc_max_token_wait_cycles,
               "maximum commit-token arbitration wait in cycles"),
      ADD_STAT(m_tcc_token_wait_transactions,
               "transaction attempts that entered token arbitration"),
      ADD_STAT(m_tcc_token_hold_cycles,
               "cycles for which a transaction held the commit token"),
      ADD_STAT(m_tcc_max_token_hold_cycles,
               "maximum commit-token hold time in cycles"),
      ADD_STAT(m_tcc_token_hold_transactions,
               "transaction attempts that released an acquired token"),
      ADD_STAT(m_tcc_protected_token_deadline_arms,
               "ordinary token holds monitored by a live service deadline"),
      ADD_STAT(m_tcc_protected_token_deadline_completions,
               "monitored ordinary token holds completed within the bound"),
      ADD_STAT(m_tcc_protected_token_deadline_cancellations,
               "monitored token holds cancelled before commit"),
      ADD_STAT(m_tcc_protected_token_deadline_stale_events,
               "retired token service deadline events ignored"),
      ADD_STAT(m_tcc_protected_service_phase_deadline_arms,
               "packet, collect, publish, or release deadlines armed"),
      ADD_STAT(m_tcc_protected_service_phase_deadline_completions,
               "protected service phases completed within their bound"),
      ADD_STAT(m_tcc_protected_service_phase_deadline_cancellations,
               "protected service phase deadlines cancelled before commit"),
      ADD_STAT(m_tcc_protected_service_phase_deadline_stale_events,
               "retired protected service phase deadline events ignored"),
      ADD_STAT(m_tcc_configured_token_hold_bound_cycles,
               "configured static upper bound for a non-overflow token hold"),
      ADD_STAT(m_tcc_token_hold_bound_checks,
               "successful non-overflow token holds checked against H_bound"),
      ADD_STAT(m_tcc_token_hold_bound_violations,
               "checked token holds that exceeded configured H_bound"),
      ADD_STAT(m_tcc_token_hold_bound_overflow_exclusions,
               "successful overflow transactions excluded from H_bound"),
      ADD_STAT(m_tcc_max_checked_token_hold_cycles,
               "maximum non-overflow successful token hold checked"),
      ADD_STAT(m_tcc_configured_packet_bound_cycles,
               "configured commit-packet serialization bound"),
      ADD_STAT(m_tcc_configured_collect_bound_cycles,
               "configured commit-data collection bound"),
      ADD_STAT(m_tcc_configured_install_bound_cycles,
               "configured directory installation bound"),
      ADD_STAT(m_tcc_configured_l1_publish_bound_cycles,
               "configured multicast L1 publication bound"),
      ADD_STAT(m_tcc_configured_publish_bound_cycles,
               "configured parallel publication bound"),
      ADD_STAT(m_tcc_configured_release_bound_cycles,
               "configured atomic-release bound"),
      ADD_STAT(m_tcc_configured_control_bound_cycles,
               "configured residual control bound"),
      ADD_STAT(m_tcc_token_hold_phase_bound_checks,
               "individual token-hold phases checked against bounds"),
      ADD_STAT(m_tcc_token_hold_phase_bound_violations,
               "individual token-hold phases exceeding their bounds"),
      ADD_STAT(m_tcc_max_checked_packet_cycles,
               "maximum checked commit-packet serialization time"),
      ADD_STAT(m_tcc_max_checked_collect_cycles,
               "maximum checked commit-data collection time"),
      ADD_STAT(m_tcc_max_checked_install_cycles,
               "maximum checked directory installation time"),
      ADD_STAT(m_tcc_max_checked_l1_publish_cycles,
               "maximum checked multicast L1 publication time"),
      ADD_STAT(m_tcc_max_checked_publish_cycles,
               "maximum checked parallel publication time"),
      ADD_STAT(m_tcc_max_checked_release_cycles,
               "maximum checked atomic-release time"),
      ADD_STAT(m_tcc_max_checked_control_cycles,
               "maximum checked residual control time"),
      ADD_STAT(m_tcc_fifo_enqueues,
               "commit requests admitted to the strict FIFO"),
      ADD_STAT(m_tcc_fifo_grants,
               "strict FIFO requests granted the commit token"),
      ADD_STAT(m_tcc_fifo_cancellations,
               "strict FIFO requests removed before grant"),
      ADD_STAT(m_tcc_fifo_same_tick_reorders,
               "queued requests shifted by a lower core id in the same tick"),
      ADD_STAT(m_tcc_fifo_requests_ahead,
               "sum of owner and FIFO requests ahead at admission"),
      ADD_STAT(m_tcc_fifo_max_requests_ahead,
               "maximum owner and FIFO requests ahead at admission"),
      ADD_STAT(m_tcc_fifo_queue_wait_cycles,
               "cycles from strict FIFO admission to token grant"),
      ADD_STAT(m_tcc_fifo_max_queue_wait_cycles,
               "maximum cycles from strict FIFO admission to token grant"),
      ADD_STAT(m_tcc_fifo_release_to_grant_cycles,
               "cycles from a backlogged token release to the next FIFO grant"),
      ADD_STAT(m_tcc_fifo_max_release_to_grant_cycles,
               "maximum backlogged release-to-next-grant gap in cycles"),
      ADD_STAT(m_tcc_fifo_release_to_grant_samples,
               "FIFO grants preceded by a backlogged token release"),
      ADD_STAT(m_tcc_configured_release_to_grant_bound_cycles,
               "configured FIFO backlogged release-to-grant bound"),
      ADD_STAT(m_tcc_release_to_grant_bound_checks,
               "FIFO release-to-grant gaps checked against P_bound"),
      ADD_STAT(m_tcc_release_to_grant_bound_violations,
               "FIFO release-to-grant gaps exceeding P_bound"),
      ADD_STAT(m_tcc_max_checked_release_to_grant_cycles,
               "maximum FIFO release-to-grant gap checked"),
      ADD_STAT(m_tcc_fifo_handoff_bound_checks,
               "release and head-transfer grant segments checked against G"),
      ADD_STAT(m_tcc_fifo_handoff_bound_violations,
               "release or head-transfer grant segments exceeding G"),
      ADD_STAT(m_tcc_max_checked_fifo_handoff_cycles,
               "maximum checked release/head-transfer grant segment"),
      ADD_STAT(m_tcc_fifo_head_transfer_to_grant_cycles,
               "cycles from an idle head cancellation to successor grant"),
      ADD_STAT(m_tcc_fifo_max_head_transfer_to_grant_cycles,
               "maximum idle-head cancellation-to-successor grant gap"),
      ADD_STAT(m_tcc_fifo_head_transfer_to_grant_samples,
               "FIFO grants preceded by an idle head cancellation"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_arms,
               "FIFO release/head-transfer G deadline segments armed"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_met_grants,
               "armed FIFO G deadlines retired by an on-time grant"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_demotions,
               "armed FIFO G deadlines retired by same-tick reordering"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_cancellations,
               "armed FIFO G deadlines retired by head cancellation"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_aborts,
               "transactions aborted after a FIFO G deadline"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_event_aborts,
               "FIFO G deadline aborts initiated by timer events"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_synchronous_aborts,
               "FIFO G deadline aborts caught before token grant"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_stale_events,
               "FIFO G deadline events ignored after handoff state changed"),
      ADD_STAT(m_tcc_fifo_handoff_deadline_head_transfer_arms,
               "FIFO G deadline segments started after head cancellation"),
      ADD_STAT(m_tcc_fifo_handoff_test_delay_activations,
               "verification-only release-relative grant delays activated"),
      ADD_STAT(m_tcc_max_fifo_handoff_deadline_abort_cycles,
               "maximum handoff-to-G-deadline-abort latency"),
      ADD_STAT(m_tcc_configured_fifo_wcl_bound_cycles,
               "configured FIFO commit-wait worst-case latency bound"),
      ADD_STAT(m_tcc_fifo_wcl_bound_checks,
               "successful FIFO commits checked against WCL_bound"),
      ADD_STAT(m_tcc_fifo_wcl_bound_violations,
               "successful FIFO commits exceeding WCL_bound"),
      ADD_STAT(m_tcc_fifo_wcl_bound_overflow_exclusions,
               "overflow transactions excluded from FIFO WCL_bound"),
      ADD_STAT(m_tcc_fifo_wcl_bound_ordered_exclusions,
               "ordered transactions excluded from FIFO WCL_bound"),
      ADD_STAT(m_tcc_max_checked_fifo_wcl_cycles,
               "maximum successful FIFO commit wait checked"),
      ADD_STAT(m_tcc_fifo_idle_head_to_grant_cycles,
               "cycles from idle-head FIFO admission to token grant"),
      ADD_STAT(m_tcc_fifo_max_idle_head_to_grant_cycles,
               "maximum idle-head FIFO admission-to-grant latency"),
      ADD_STAT(m_tcc_fifo_idle_head_to_grant_samples,
               "FIFO grants originating from an idle-head admission"),
      ADD_STAT(m_tcc_configured_idle_head_to_grant_bound_cycles,
               "configured idle-head admission-to-grant A bound"),
      ADD_STAT(m_tcc_idle_head_to_grant_bound_checks,
               "idle-head admission-to-grant samples checked against A"),
      ADD_STAT(m_tcc_idle_head_to_grant_bound_violations,
               "idle-head admission-to-grant samples exceeding A"),
      ADD_STAT(m_tcc_max_checked_idle_head_to_grant_cycles,
               "maximum idle-head admission-to-grant latency checked"),
      ADD_STAT(m_tcc_idle_head_deadline_arms,
               "idle-head admission-to-grant deadline events armed"),
      ADD_STAT(m_tcc_idle_head_deadline_met_grants,
               "armed idle-head deadlines retired by an on-time grant"),
      ADD_STAT(m_tcc_idle_head_deadline_demotions,
               "armed idle-head deadlines retired by same-tick demotion"),
      ADD_STAT(m_tcc_idle_head_deadline_cancellations,
               "armed idle-head deadlines retired by transaction cancel"),
      ADD_STAT(m_tcc_idle_head_deadline_aborts,
               "transactions aborted after the idle-head grant deadline"),
      ADD_STAT(m_tcc_idle_head_deadline_event_aborts,
               "idle-head deadline aborts initiated by the timer event"),
      ADD_STAT(m_tcc_idle_head_deadline_synchronous_aborts,
               "idle-head deadline aborts caught before token acquisition"),
      ADD_STAT(m_tcc_idle_head_deadline_stale_events,
               "idle-head deadline events safely ignored after state change"),
      ADD_STAT(m_tcc_max_idle_head_deadline_abort_cycles,
               "maximum admission-to-deadline-abort latency in cycles"),
      ADD_STAT(m_tcc_configured_fifo_e2e_bound_cycles,
               "configured FIFO admission-to-terminal WCL bound"),
      ADD_STAT(m_tcc_fifo_e2e_bound_checks,
               "successful FIFO commits checked against end-to-end WCL"),
      ADD_STAT(m_tcc_fifo_e2e_bound_violations,
               "successful FIFO commits exceeding end-to-end WCL"),
      ADD_STAT(m_tcc_fifo_e2e_bound_overflow_exclusions,
               "overflow transactions excluded from FIFO end-to-end WCL"),
      ADD_STAT(m_tcc_fifo_e2e_bound_ordered_exclusions,
               "ordered transactions excluded from FIFO end-to-end WCL"),
      ADD_STAT(m_tcc_fifo_e2e_bound_abort_exclusions,
               "aborted FIFO attempts excluded from end-to-end WCL"),
      ADD_STAT(m_tcc_fifo_e2e_bound_preadmission_exclusions,
               "FIFO commits whose TCOMMIT preceded FIFO admission"),
      ADD_STAT(m_tcc_fifo_e2e_bound_test_gate_exclusions,
               "verification-gated commits excluded from end-to-end WCL"),
      ADD_STAT(m_tcc_fifo_e2e_bound_head_transfer_exclusions,
               "commits excluded after a cancelling head reset their G "
               "segment"),
      ADD_STAT(m_tcc_max_checked_fifo_e2e_cycles,
               "maximum FIFO admission-to-terminal latency checked"),
      ADD_STAT(m_tcc_packet_wait_cycles,
               "cycles spent on modeled commit-packet serialization"),
      ADD_STAT(m_tcc_max_packet_wait_cycles,
               "maximum commit-packet serialization wait in cycles"),
      ADD_STAT(m_tcc_packet_wait_transactions,
               "transactions that entered commit-packet serialization"),
      ADD_STAT(m_tcc_max_commit_data_wait_cycles,
               "maximum collect-phase acknowledgement wait in cycles"),
      ADD_STAT(m_tcc_max_commit_publish_wait_cycles,
               "maximum publish-phase acknowledgement wait in cycles"),
      ADD_STAT(m_tcc_max_commit_release_wait_cycles,
               "maximum release-phase acknowledgement wait in cycles"),
      ADD_STAT(m_tcc_aborted_transaction_cycles,
               "cycles consumed by transaction attempts that aborted"),
      ADD_STAT(m_tcc_max_aborted_transaction_cycles,
               "maximum cycles consumed by one aborted transaction attempt"),
      ADD_STAT(m_tcc_token_blocker_observations,
               "failed token attempts with a known blocking context"),
      ADD_STAT(m_tcc_token_blocker_switches,
               "changes in the context blocking one token waiter"),
      ADD_STAT(m_tcc_unknown_token_blocker_observations,
               "failed token attempts without an identifiable blocker"),
      ADD_STAT(m_tcc_token_blocker_wait_cycles,
               "token wait cycles attributed to identified blockers"),
      ADD_STAT(m_tcc_max_token_blocker_wait_cycles,
               "maximum continuous wait attributed to one blocker"),
      ADD_STAT(m_tcc_max_token_blocker_context,
               "context responsible for the maximum blocker interval"),
      ADD_STAT(m_tcc_max_token_blocker_transaction,
               "transaction responsible for the maximum blocker interval"),
      ADD_STAT(m_tcc_execution_cycle_distribution,
               "distribution of transaction execution-phase cycles"),
      ADD_STAT(m_tcc_token_wait_cycle_distribution,
               "distribution of commit-token arbitration cycles"),
      ADD_STAT(m_tcc_token_hold_cycle_distribution,
               "distribution of commit-token hold cycles"),
      ADD_STAT(m_tcc_fifo_requests_ahead_distribution,
               "fixed-bin distribution of requests ahead at FIFO admission"),
      ADD_STAT(m_tcc_fifo_queue_wait_cycle_distribution,
               "distribution of strict FIFO queue-wait cycles"),
      ADD_STAT(m_tcc_fifo_release_to_grant_distribution,
               "distribution of backlogged release-to-next-grant cycles"),
      ADD_STAT(m_tcc_packet_wait_cycle_distribution,
               "distribution of commit-packet serialization cycles"),
      ADD_STAT(m_tcc_commit_data_wait_distribution,
               "distribution of collect-phase wait cycles"),
      ADD_STAT(m_tcc_commit_publish_wait_distribution,
               "distribution of publish-phase wait cycles"),
      ADD_STAT(m_tcc_commit_release_wait_distribution,
               "distribution of release-phase wait cycles"),
      ADD_STAT(m_tcc_aborted_transaction_cycle_distribution,
               "distribution of aborted transaction-attempt cycles"),
      ADD_STAT(m_tcc_committed_transaction_cycles,
               "cycles in successfully committed TCC transaction attempts"),
      ADD_STAT(m_tcc_committed_transaction_instructions,
               "instructions in successfully committed TCC attempts"),
      ADD_STAT(m_tcc_first_conflict_age_cycles,
               "transaction cycles elapsed at the first conflict in a "
               "retry chain"),
      ADD_STAT(m_tcc_first_conflict_age_instructions,
               "transaction instructions elapsed at the first conflict in "
               "a retry chain"),
      ADD_STAT(m_tcc_conflict_recovery_cycles,
               "cycles from first conflict through eventual successful "
               "retry commit"),
      ADD_STAT(m_tcc_conflict_recovery_instructions,
               "instructions retired from first conflict through eventual "
               "successful retry commit"),
      ADD_STAT(m_tcc_conflict_final_retry_cycles,
               "cycles in the final successful attempt of a conflict retry "
               "chain"),
      ADD_STAT(m_tcc_conflict_final_retry_instructions,
               "instructions in the final successful attempt of a conflict "
               "retry chain"),
      ADD_STAT(m_tcc_conflict_estimated_remaining_cycles,
               "estimated remaining cycles at first conflict, using the "
               "final successful retry as a transaction-length proxy"),
      ADD_STAT(m_tcc_conflict_estimated_remaining_instructions,
               "estimated remaining instructions at first conflict, using "
               "the final successful retry as a transaction-length proxy"),
      ADD_STAT(m_tcc_conflict_estimated_progress_percent,
               "estimated percent of transaction instructions completed at "
               "first conflict, capped at 100"),
      ADD_STAT(m_tcc_conflict_progress_recovered_samples,
               "first-conflict samples followed through a successful retry"),
      ADD_STAT(m_tcc_conflict_progress_repeated_aborts,
               "additional conflict aborts before a sampled retry succeeds"),
      ADD_STAT(m_tcc_conflict_progress_censored_samples,
               "pending conflict samples ended by an explicit abort"),
      ADD_STAT(m_tcc_conflict_progress_proxy_clamps,
               "samples whose conflict age exceeded the successful-retry "
               "length proxy")
{
    fatal_if(!m_icache || !m_dcache, "TCC requires separate I/D cache refs");
    fatal_if(!m_write_buffer_capacity || !m_write_set_capacity ||
                 !m_commit_line_capacity ||
                 !m_read_set_capacity,
             "TCC capacities must be non-zero");
    fatal_if(m_conflict_aware_commit_deferral &&
              !m_conflict_aware_commit_max_cycles,
              "Conflict-aware commit deferral requires a non-zero bound");
    fatal_if(m_retry_priority_deferral && !m_retry_priority_max_cycles,
             "Retry-priority deferral requires a non-zero bound");
    fatal_if(m_retry_priority_deferral && !m_retry_priority_min_aborts,
             "Retry-priority deferral requires a non-zero abort threshold");
    fatal_if(m_retry_priority_exclusive && !m_retry_priority_deferral,
             "Exclusive retry-priority protection requires retry deferral");
    fatal_if(m_conflict_aware_commit_deferral && m_retry_priority_deferral,
             "Commit-ready and retry-priority deferral cannot both be enabled");
    fatal_if(!m_retry_abort_bound_check && m_bound_retry_aborts,
             "A retry-abort bound requires retry-abort bound checking");
    fatal_if(m_enforce_retry_abort_bound && !m_retry_abort_bound_check,
             "Retry-abort bound enforcement requires bound checking");
    fatal_if(m_enforce_retry_abort_bound &&
                 !m_ruby_system->tccFairCommitArbiter(),
             "Retry-abort bound enforcement requires the strict fair FIFO "
             "arbiter");
    fatal_if(m_retry_recovery_timing_check &&
                 !m_enforce_retry_abort_bound,
             "Retry-recovery timing checking requires retry-bound "
             "enforcement");
    fatal_if(!m_retry_recovery_timing_check &&
                 (m_bound_recovery_pretoken_cycles ||
                  m_bound_recovery_token_wait_cycles ||
                  m_bound_recovery_execution_cycles ||
                  m_bound_recovery_commit_cycles),
             "Retry-recovery timing bounds require timing checking");
    fatal_if(m_logical_response_bound_check &&
                 !m_retry_recovery_timing_check,
             "Logical response bound checking requires retry-recovery "
             "timing checking");
    fatal_if(!m_logical_response_bound_check &&
                 (m_bound_logical_attempt_cycles ||
                  m_bound_logical_retry_gap_cycles ||
                  m_compose_logical_attempt_bound),
             "Logical attempt and retry-gap bounds require logical "
             "response bound checking");
    fatal_if(m_compose_logical_attempt_bound &&
                 m_bound_logical_attempt_cycles,
             "A composed logical attempt bound cannot be combined with a "
             "manually configured complete attempt bound");
    fatal_if(m_compose_logical_attempt_bound &&
                 (!m_enforce_logical_execution_deadline ||
                  !m_enforce_logical_terminal_pretoken_deadline ||
                  !m_token_hold_bound_check),
             "Composed logical attempt bounds require execution and "
             "pre-token deadline enforcement plus token-hold bound checking");
    fatal_if(m_enforce_logical_retry_gap_deadline &&
                 !m_logical_response_bound_check,
             "Logical retry-gap deadline enforcement requires logical "
             "response bound checking");
    fatal_if(m_abort_drain_bound_check &&
                 !m_logical_response_bound_check,
             "Abort-drain bound checking requires logical response bound "
             "checking");
    fatal_if(m_abort_drain_bound_check &&
                 (!m_bound_ifetch_response_cycles ||
                  !m_bound_data_response_cycles),
             "Abort-drain bound checking requires non-zero instruction and "
             "data response bounds");
    fatal_if(!m_abort_drain_bound_check &&
                 (m_bound_ifetch_response_cycles ||
                  m_bound_data_response_cycles),
             "Instruction/data response bounds require abort-drain bound "
             "checking");
    fatal_if(m_enforce_logical_execution_deadline &&
                 !m_logical_response_bound_check,
             "Logical execution deadline enforcement requires logical "
             "response bound checking");
    fatal_if(!m_enforce_logical_execution_deadline &&
                 m_bound_logical_execution_cycles,
             "A logical execution budget requires execution deadline "
             "enforcement");
    fatal_if(!m_compose_logical_attempt_bound &&
                 m_enforce_logical_execution_deadline &&
                 m_bound_logical_execution_cycles >
                     m_bound_logical_attempt_cycles,
             "The logical execution budget cannot exceed the complete "
             "ordinary-attempt bound");
    fatal_if(m_enforce_logical_terminal_pretoken_deadline &&
                 !m_logical_response_bound_check,
             "Logical pre-token terminal deadline enforcement requires "
             "logical response bound checking");
    fatal_if(!m_enforce_logical_terminal_pretoken_deadline &&
                 m_bound_logical_terminal_pretoken_cycles,
             "A logical pre-token terminal budget requires deadline "
             "enforcement");
    fatal_if(!m_compose_logical_attempt_bound &&
                 m_enforce_logical_terminal_pretoken_deadline &&
                 m_bound_logical_terminal_pretoken_cycles >
                     m_bound_logical_attempt_cycles,
             "The logical pre-token terminal budget cannot exceed the "
             "complete ordinary-attempt bound");
    fatal_if(m_test_retry_gap_extra_delay_cycles &&
                 !m_enforce_logical_retry_gap_deadline,
             "The retry-gap test delay requires retry-gap deadline "
             "enforcement");
    if (m_retry_abort_bound_check)
        m_tcc_configured_retry_abort_bound = m_bound_retry_aborts;
    if (m_retry_recovery_timing_check) {
        m_tcc_configured_recovery_pretoken_bound_cycles =
            m_bound_recovery_pretoken_cycles;
        m_tcc_configured_recovery_token_wait_bound_cycles =
            m_bound_recovery_token_wait_cycles;
        m_tcc_configured_recovery_execution_bound_cycles =
            m_bound_recovery_execution_cycles;
        m_tcc_configured_recovery_commit_bound_cycles =
            m_bound_recovery_commit_cycles;
        uint64_t total = checkedBoundAdd(
            m_bound_recovery_pretoken_cycles,
            m_bound_recovery_token_wait_cycles,
            "recovery pre-token + token-wait bounds");
        total = checkedBoundAdd(
            total, m_bound_recovery_execution_cycles,
            "recovery pre-token/wait + execution bounds");
        m_tcc_configured_recovery_total_bound_cycles = checkedBoundAdd(
            total, m_bound_recovery_commit_cycles,
            "recovery phase bound sum");
    }
    if (m_logical_response_bound_check) {
        m_tcc_configured_logical_retry_gap_bound_cycles =
            m_bound_logical_retry_gap_cycles;
        if (!m_compose_logical_attempt_bound) {
            m_tcc_configured_logical_attempt_bound_cycles =
                m_bound_logical_attempt_cycles;
            const uint64_t attempt_gap = checkedBoundAdd(
                m_bound_logical_attempt_cycles,
                m_bound_logical_retry_gap_cycles,
                "logical ordinary-attempt + retry-gap bounds");
            const uint64_t retries = checkedBoundMultiply(
                m_bound_retry_aborts, attempt_gap,
                "logical retry count * attempt/gap bounds");
            m_tcc_configured_logical_response_bound_cycles = checkedBoundAdd(
                retries,
                static_cast<uint64_t>(
                    m_tcc_configured_recovery_total_bound_cycles.value()),
                "logical retries + final recovery bound");
        }
    }
    if (m_abort_drain_bound_check) {
        m_tcc_configured_ifetch_response_bound_cycles =
            m_bound_ifetch_response_cycles;
        m_tcc_configured_data_response_bound_cycles =
            m_bound_data_response_cycles;
    }
    if (m_enforce_logical_execution_deadline) {
        m_tcc_configured_logical_execution_bound_cycles =
            m_bound_logical_execution_cycles;
    }
    if (m_enforce_logical_terminal_pretoken_deadline) {
        m_tcc_configured_logical_terminal_pretoken_bound_cycles =
            m_bound_logical_terminal_pretoken_cycles;
    }
    fatal_if(m_token_hold_bound_check &&
                 (!m_bound_collect_cycles_per_line ||
                  !m_bound_install_cycles_per_line ||
                  !m_bound_l1_ack_cycles_per_message ||
                  !m_bound_release_cycles_per_line),
             "TCC token-hold bound checking requires non-zero collect, "
             "install, L1-ack, and release service assumptions");
    fatal_if(m_fail_stop_protected_service_deadlines &&
                 !m_compose_logical_attempt_bound,
             "Protected service fail-stop deadlines require the composed "
             "ordinary-attempt bound");
    fatal_if(m_fifo_wcl_bound_check && !m_token_hold_bound_check,
             "FIFO WCL checking requires token-hold bound checking");
    fatal_if(m_fifo_wcl_bound_check &&
                 !m_ruby_system->tccFairCommitArbiter(),
             "FIFO WCL checking requires the strict fair FIFO arbiter");
    fatal_if(m_fifo_wcl_bound_check &&
                 !m_bound_release_to_grant_cycles,
             "FIFO WCL checking requires a non-zero release-to-grant bound");
    fatal_if(m_enforce_release_to_grant_deadline &&
                 !m_ruby_system->tccFairCommitArbiter(),
             "Release-to-grant deadline enforcement requires the strict "
             "fair FIFO arbiter");
    fatal_if(m_enforce_release_to_grant_deadline &&
                 !m_bound_release_to_grant_cycles,
             "Release-to-grant deadline enforcement requires a non-zero "
             "G bound");
    fatal_if(m_enforce_release_to_grant_deadline && !m_event_driven_commit,
             "Release-to-grant deadline enforcement requires event-driven "
             "commit wakeup and rollback");
    fatal_if(m_fifo_wcl_bound_check &&
                 (m_conflict_aware_commit_deferral ||
                  m_retry_priority_deferral),
             "FIFO WCL checking does not cover pre-FIFO commit deferral");
    fatal_if(m_fifo_end_to_end_bound_check && !m_fifo_wcl_bound_check,
             "FIFO end-to-end WCL checking requires ready-service WCL "
             "checking");
    fatal_if(m_fifo_end_to_end_bound_check &&
                 !m_bound_idle_head_to_grant_cycles,
             "FIFO end-to-end WCL checking requires a non-zero idle-head "
             "admission-to-grant bound");
    fatal_if(m_fifo_end_to_end_bound_check && !m_event_driven_commit,
             "FIFO end-to-end WCL checking requires event-driven commit "
             "wakeup");
    fatal_if(m_fifo_end_to_end_bound_check && !m_bounded_commit_prepare,
             "FIFO end-to-end WCL checking requires bounded commit-data "
             "preparation retries");
    fatal_if(m_enforce_idle_head_to_grant_deadline &&
                 !m_ruby_system->tccFairCommitArbiter(),
             "Idle-head admission deadline enforcement requires the strict "
             "fair FIFO arbiter");
    fatal_if(m_enforce_idle_head_to_grant_deadline &&
                 !m_bound_idle_head_to_grant_cycles,
             "Idle-head admission deadline enforcement requires a non-zero "
             "admission-to-grant bound");
    fatal_if(m_enforce_idle_head_to_grant_deadline && !m_event_driven_commit,
             "Idle-head admission deadline enforcement requires event-driven "
             "commit wakeup and rollback");
    fatal_if(m_test_pretoken_delay_cycles && !m_event_driven_commit,
             "The verification-only pre-token delay requires event-driven "
             "commit wakeup");
    fatal_if(m_test_pretoken_delay_once && !m_test_pretoken_delay_cycles,
             "The one-shot pre-token delay option requires a non-zero delay");
    fatal_if(m_test_release_to_grant_delay_cycles &&
                 (!m_ruby_system->tccFairCommitArbiter() ||
                  !m_event_driven_commit),
             "The verification-only handoff delay requires strict FIFO and "
             "event-driven commit wakeup");
    fatal_if(m_test_release_to_grant_delay_once &&
                 !m_test_release_to_grant_delay_cycles,
             "The one-shot handoff delay option requires a non-zero delay");
    fatal_if(s_by_context.count(m_version),
             "Multiple TCC sequencers registered for context %u", m_version);

    const auto progress_flags = statistics::pdf | statistics::dist |
        statistics::nozero | statistics::nonan;
    m_tm_commit_wait_distribution.init(0, 65536, 16).flags(
        progress_flags);
    m_tcc_committed_transaction_cycles.init(20).flags(progress_flags);
    m_tcc_committed_transaction_instructions.init(20).flags(progress_flags);
    m_tcc_first_conflict_age_cycles.init(20).flags(progress_flags);
    m_tcc_first_conflict_age_instructions.init(20).flags(progress_flags);
    m_tcc_conflict_recovery_cycles.init(20).flags(progress_flags);
    m_tcc_conflict_recovery_instructions.init(20).flags(progress_flags);
    m_tcc_conflict_final_retry_cycles.init(20).flags(progress_flags);
    m_tcc_conflict_final_retry_instructions.init(20).flags(progress_flags);
    m_tcc_conflict_estimated_remaining_cycles.init(20).flags(progress_flags);
    m_tcc_conflict_estimated_remaining_instructions.init(20).flags(
        progress_flags);
    m_tcc_conflict_estimated_progress_percent.init(20).flags(progress_flags);
    m_tcc_execution_cycle_distribution.init(20).flags(progress_flags);
    m_tcc_token_wait_cycle_distribution.init(20).flags(progress_flags);
    m_tcc_token_hold_cycle_distribution.init(20).flags(progress_flags);
    m_tcc_fifo_requests_ahead_distribution.init(0, 256, 1).flags(
        progress_flags);
    m_tcc_fifo_queue_wait_cycle_distribution.init(20).flags(progress_flags);
    m_tcc_fifo_release_to_grant_distribution.init(20).flags(progress_flags);
    m_tcc_packet_wait_cycle_distribution.init(20).flags(progress_flags);
    m_tcc_commit_data_wait_distribution.init(20).flags(progress_flags);
    m_tcc_commit_publish_wait_distribution.init(20).flags(progress_flags);
    m_tcc_commit_release_wait_distribution.init(20).flags(progress_flags);
    m_tcc_aborted_transaction_cycle_distribution.init(20).flags(
        progress_flags);

    s_by_context[m_version] = this;
    m_ruby_system->registerTCCSequencer(m_version, this);
}

TCCSequencer::~TCCSequencer()
{
    for (auto it = s_compat_rmw_owners.begin();
         it != s_compat_rmw_owners.end();) {
        if (it->second == this)
            it = s_compat_rmw_owners.erase(it);
        else
            ++it;
    }
    m_ruby_system->unregisterTCCSequencer(m_version, this);
    auto it = s_by_context.find(m_version);
    if (it != s_by_context.end() && it->second == this)
        s_by_context.erase(it);
}

TCCSequencer *
TCCSequencer::forContext(ContextID context_id)
{
    auto it = s_by_context.find(context_id);
    return it == s_by_context.end() ? nullptr : it->second;
}

Addr
TCCSequencer::lineAddress(Addr address) const
{
    return makeLineAddress(address);
}

bool
TCCSequencer::readSetContains(Addr line) const
{
    return m_read_versions.count(line) || m_read_victim.count(line);
}

bool
TCCSequencer::readWouldOverflow(Addr address) const
{
    Addr line = lineAddress(address);
    return !m_read_overflowed && !readSetContains(line) &&
           m_read_versions.size() >= m_read_set_capacity &&
           m_read_victim.size() >= m_read_set_capacity;
}

bool
TCCSequencer::writeBytesWouldOverflow(PacketPtr pkt) const
{
    if (m_write_byte_overflowed)
        return false;
    size_t new_bytes = 0;
    for (unsigned i = 0; i < pkt->getSize(); ++i) {
        if (!m_write_buffer.count(pkt->getAddr() + i))
            ++new_bytes;
    }
    return m_write_buffer.size() + new_bytes > m_write_buffer_capacity;
}

bool
TCCSequencer::writeLinesWouldOverflow(PacketPtr pkt) const
{
    if (m_write_line_overflowed)
        return false;
    std::set<Addr> new_lines;
    for (unsigned i = 0; i < pkt->getSize(); ++i) {
        const Addr line = lineAddress(pkt->getAddr() + i);
        if (!m_write_lines.count(line))
            new_lines.insert(line);
    }
    return m_write_lines.size() + new_lines.size() > m_write_set_capacity;
}

bool
TCCSequencer::abortIfFifoIdleHeadDeadlineExpired(bool asynchronous)
{
    if (!m_fifo_idle_head_deadline_armed)
        return false;

    fatal_if(!m_enforce_idle_head_to_grant_deadline || !m_tm_active ||
                 !m_commit_waiting || !m_fifo_queue_active ||
                 !m_fifo_admission_valid || !m_fifo_idle_head_admission,
             "TCC context %u checked an invalid idle-head deadline state",
             m_version);
    fatal_if(m_commit_token_acquired || m_commit_data_sent ||
                 m_commit_publish_sent || m_commit_release_sent,
             "TCC context %u attempted an idle-head deadline abort after "
             "token grant or publication", m_version);
    fatal_if(m_fifo_idle_head_deadline_admission_tick !=
                 m_fifo_admission_tick,
             "TCC context %u idle-head deadline changed its admission tick",
             m_version);

    const uint64_t cycles = static_cast<uint64_t>(ticksToCycles(
        curTick() - m_fifo_idle_head_deadline_admission_tick));
    if (cycles <= m_bound_idle_head_to_grant_cycles)
        return false;

    disarmFifoIdleHeadDeadline();
    ++m_tcc_idle_head_deadline_aborts;
    if (asynchronous)
        ++m_tcc_idle_head_deadline_event_aborts;
    else
        ++m_tcc_idle_head_deadline_synchronous_aborts;
    if (cycles > m_tcc_max_idle_head_deadline_abort_cycles.value())
        m_tcc_max_idle_head_deadline_abort_cycles = cycles;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"FIFO_IDLE_HEAD_DEADLINE_ABORT\","
            "\"core\":%u,\"tx\":%llu,\"elapsed\":%llu,\"bound\":%u,"
            "\"source\":\"%s\"}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(cycles),
            m_bound_idle_head_to_grant_cycles,
            asynchronous ? "event" : "pre_grant");
    tmAbort(false, false, false, true);
    if (asynchronous)
        pseudo_inst::scheduleTmConflictRestart(m_version, false);
    return true;
}

void
TCCSequencer::disarmFifoIdleHeadDeadline()
{
    if (!m_fifo_idle_head_deadline_armed)
        return;
    fatal_if(m_fifo_idle_head_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted idle-head deadline generations",
             m_version);
    m_fifo_idle_head_deadline_armed = false;
    m_fifo_idle_head_deadline_admission_tick = 0;
    ++m_fifo_idle_head_deadline_generation;
}

void
TCCSequencer::armFifoIdleHeadDeadline()
{
    fatal_if(m_fifo_idle_head_deadline_armed,
             "TCC context %u armed two idle-head deadlines", m_version);
    fatal_if(!m_enforce_idle_head_to_grant_deadline || !m_tm_active ||
                 !m_commit_waiting || !m_fifo_queue_active ||
                 !m_fifo_admission_valid || !m_fifo_idle_head_admission ||
                 m_commit_token_acquired || m_commit_data_sent,
             "TCC context %u armed an invalid idle-head deadline", m_version);
    fatal_if(m_fifo_idle_head_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted idle-head deadline generations",
             m_version);

    ++m_fifo_idle_head_deadline_generation;
    m_fifo_idle_head_deadline_armed = true;
    m_fifo_idle_head_deadline_admission_tick = m_fifo_admission_tick;
    const uint64_t generation = m_fifo_idle_head_deadline_generation;
    const uint64_t serial = m_transaction_serial;
    const Tick admission_tick = m_fifo_admission_tick;
    ++m_tcc_idle_head_deadline_arms;
    m_tcc_configured_idle_head_to_grant_bound_cycles =
        m_bound_idle_head_to_grant_cycles;

    const uint64_t delay = checkedBoundAdd(
        static_cast<uint64_t>(m_bound_idle_head_to_grant_cycles), 1,
        "idle-head deadline edge");
    schedule(new EventFunctionWrapper(
        [this, generation, serial, admission_tick] {
            if (!m_fifo_idle_head_deadline_armed ||
                generation != m_fifo_idle_head_deadline_generation) {
                ++m_tcc_idle_head_deadline_stale_events;
                return;
            }
            fatal_if(serial != m_transaction_serial ||
                         admission_tick != m_fifo_admission_tick ||
                         admission_tick !=
                             m_fifo_idle_head_deadline_admission_tick,
                     "TCC context %u retained a live idle-head deadline "
                     "for a different transaction or admission",
                     m_version);
            fatal_if(m_commit_token_acquired || m_commit_data_sent ||
                         m_commit_publish_sent || m_commit_release_sent,
                     "TCC context %u retained a live idle-head deadline "
                     "after token grant or publication",
                     m_version);
            fatal_if(!m_tm_active || !m_commit_waiting ||
                         !m_fifo_queue_active || !m_fifo_admission_valid ||
                         !m_fifo_idle_head_admission,
                     "TCC context %u reached an inconsistent idle-head "
                     "deadline event", m_version);
            fatal_if(!abortIfFifoIdleHeadDeadlineExpired(true),
                     "TCC context %u idle-head deadline event fired before "
                     "the configured bound elapsed", m_version);
        }, "TCC FIFO idle-head admission deadline"),
        clockEdge(Cycles(delay)));
}

bool
TCCSequencer::tryAcquireCommitToken()
{
    if (m_commit_token_acquired)
        return true;
    // The complete pre-token terminal budget is authoritative over narrower
    // FIFO deadlines.  Abort while all speculative state is still private.
    if (expireLogicalTerminalPretokenDeadline(false)) {
        tmAbort(false, false, false, true);
        return false;
    }
    // Close the same-tick race between a commit wakeup and the asynchronous
    // deadline event.  A request that has crossed A must be cancelled while
    // it is still in RubySystem's FIFO, before tccAcquireCommit() can pop it.
    if (abortIfFifoIdleHeadDeadlineExpired(false))
        return false;
    if (!m_token_wait_active) {
        m_token_wait_active = true;
        m_token_wait_start_tick = curTick();
    }
    for (const auto &[line, version] : m_read_versions) {
        for (const auto &entry : compatibilityWriteLines) {
            if (line == entry.second) {
                ++m_tcc_commit_retries;
                return false;
            }
        }
    }
    for (const auto &[line, version] : m_read_victim) {
        for (const auto &entry : compatibilityWriteLines) {
            if (line == entry.second) {
                ++m_tcc_commit_retries;
                return false;
            }
        }
    }

    if (!m_ruby_system->tccAcquireCommit(m_version)) {
        recordTokenBlocker(m_ruby_system->tccCommitBlocker(m_version));
        ++m_tcc_commit_retries;
        return false;
    }
    m_commit_token_acquired = true;
    fatal_if(m_token_hold_active,
             "TCC context %u acquired an already-active token hold",
             m_version);
    m_token_hold_active = true;
    m_token_hold_start_tick = curTick();
    retireLogicalTerminalPretokenDeadline(true);
    finishTokenWait();
    armProtectedTokenDeadline();
    ++m_tcc_commit_grants;
    return true;
}

bool
TCCSequencer::acquireForOverflow()
{
    if (m_overflow_serialized)
        return m_commit_token_acquired;
    if (m_ordered &&
        !m_ruby_system->tccOrderedCanCommit(m_sequence, m_phase)) {
        ++m_tcc_order_waits;
        return false;
    }
    if (!tryAcquireCommitToken())
        return false;
    m_overflow_serialized = true;
    ++m_tcc_overflow_serialized_transactions;
    return true;
}

bool
TCCSequencer::tmIoBegin()
{
    if (!m_tm_active)
        return true;
    if (m_doomed)
        return false;
    if (m_io_serialized)
        return m_commit_token_acquired;
    // An SE syscall can have effects which rollback cannot undo.  The paper's
    // input rule and pseudo-overflow rule both require the transaction to own
    // commit permission before executing such an operation.  Reuse the
    // overflow token path, including its ordered-phase gate and bound
    // exclusions, but count the cause separately.
    if (!acquireForOverflow())
        return false;
    m_io_serialized = true;
    ++m_tcc_io_serialized_transactions;
    validateTransactionState("tmIoBegin");
    return true;
}

bool
TCCSequencer::acquireForRetryBoundRecovery()
{
    fatal_if(!m_retry_bound_recovery_active,
             "TCC context %u requested recovery serialization outside a "
             "recovery attempt", m_version);
    if (m_retry_bound_recovery_token_acquired)
        return m_commit_token_acquired;
    if (m_ordered &&
        !m_ruby_system->tccOrderedCanCommit(m_sequence, m_phase)) {
        ++m_tcc_order_waits;
        return false;
    }
    if (!tryAcquireCommitToken())
        return false;
    m_retry_bound_recovery_token_acquired = true;
    fatal_if(!m_retry_bound_recovery_token_request_seen,
             "TCC context %u acquired a recovery token without a request "
             "marker", m_version);
    m_retry_bound_recovery_token_acquire_tick = curTick();
    ++m_tcc_retry_bound_recovery_acquisitions;
    return true;
}

void
TCCSequencer::tccRetryOverflowRequest()
{
    // RubySystem invokes this callback whenever commit-token state changes.
    // It historically woke capacity-overflow requests; bounded-retry recovery
    // uses the same Ruby retry path while keeping distinct accounting/state.
    if (m_overflow_waiting || m_retry_bound_recovery_waiting ||
        m_compat_write_waiting)
        trySendRetries();
}

void
TCCSequencer::tccRetryNetworkRequest()
{
    // A conflict abort may clear the transaction's network-wait marker while
    // RubyPort still owns a stalled CPU request in its retry list. Releasing
    // the network hold must wake that port even across the abort boundary.
    m_network_waiting = false;
    trySendRetries();
}

bool
TCCSequencer::tccDataRequestsDrained() const
{
    if (!m_UnaddressedRequestTable.empty())
        return false;
    for (const auto &[line, requests] : m_RequestTable) {
        for (const auto &request : requests) {
            if (!request.pkt->req->isInstFetch())
                return false;
        }
    }
    return true;
}

void
TCCSequencer::scheduleOverflowQuiescenceRetry()
{
    if (m_overflow_quiescence_retry_scheduled)
        return;
    m_overflow_quiescence_retry_scheduled = true;
    const uint64_t serial = m_transaction_serial;
    schedule(new EventFunctionWrapper(
        [this, serial] {
            if (m_transaction_serial != serial)
                return;
            m_overflow_quiescence_retry_scheduled = false;
            if (m_tm_active && m_overflow_waiting)
                trySendRetries();
        }, "TCC overflow network drain retry"), clockEdge(Cycles(1)));
}

void
TCCSequencer::rememberReadVersion(Addr address)
{
    // Once both levels overflow, this transaction holds commit permission.
    // No other transactional commit can invalidate subsequent reads.
    if (m_read_overflowed)
        return;
    const Addr line = lineAddress(address);
    if (readSetContains(line))
        return;
    const uint64_t version = m_ruby_system->tccVersion(line);
    if (m_read_versions.size() < m_read_set_capacity)
        m_read_versions[line] = version;
    else
        m_read_victim[line] = version;
    const size_t tracked = m_read_versions.size() + m_read_victim.size();
    if (tracked > m_tm_max_read_set_lines.value())
        m_tm_max_read_set_lines = tracked;
}

bool
TCCSequencer::loadFullyBuffered(PacketPtr pkt) const
{
    for (unsigned i = 0; i < pkt->getSize(); ++i) {
        if (!m_write_buffer.count(pkt->getAddr() + i))
            return false;
    }
    return true;
}

void
TCCSequencer::overlayBufferedBytes(PacketPtr pkt) const
{
    auto *data = pkt->getPtr<uint8_t>();
    for (unsigned i = 0; i < pkt->getSize(); ++i) {
        auto it = m_write_buffer.find(pkt->getAddr() + i);
        if (it != m_write_buffer.end())
            data[i] = it->second;
    }
}

void
TCCSequencer::bufferStore(PacketPtr pkt)
{
    bufferStoreBytes(pkt, pkt->getConstPtr<uint8_t>(), pkt->getSize(),
                     "STORE");
}

void
TCCSequencer::bufferStoreBytes(
    PacketPtr pkt, const uint8_t *data, unsigned size,
    const char *trace_event)
{
    for (unsigned i = 0; i < size; ++i) {
        Addr byte = pkt->getAddr() + i;
        m_write_buffer[byte] = data[i];
        m_write_lines.insert(lineAddress(byte));
    }
    traceBytes(trace_event, pkt, data);
    m_tm_write_bytes += size;
    if (m_write_buffer.size() > m_tm_max_write_buffer_bytes.value())
        m_tm_max_write_buffer_bytes = m_write_buffer.size();
    if (m_write_lines.size() > m_tm_max_write_set_lines.value())
        m_tm_max_write_set_lines = m_write_lines.size();
}

void
TCCSequencer::writeThroughBytes(
    Addr address, const uint8_t *bytes, unsigned size)
{
    const Addr line = lineAddress(address);
    const unsigned offset = address - line;
    fatal_if(!size || offset + size > m_ruby_system->getBlockSizeBytes(),
             "TCC overflow write crossed a cache-line boundary");
    m_overflow_segments.push_back(
        {line, offset, std::vector<uint8_t>(bytes, bytes + size)});
}

void
TCCSequencer::injectNextOverflowWrite()
{
    fatal_if(!m_tm_active || !m_write_through_active ||
                 !m_ruby_system->tccCommitOwnedBy(m_version) ||
                 !m_overflow_packet || m_overflow_segment_inflight ||
                 m_overflow_segment_index >= m_overflow_segments.size(),
             "Invalid TCC overflow Directory write on context %u", m_version);
    const auto &segment = m_overflow_segments[m_overflow_segment_index];
    DataBlock data(m_ruby_system->getBlockSizeBytes());
    data.setData(segment.bytes.data(), segment.offset, segment.bytes.size());
    m_overflow_segment_inflight = true;
    m_controller->tccInjectOverflowWrite(
        segment.line, m_version, m_transaction_serial, data,
        segment.offset, segment.bytes.size());
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"OVERFLOW_WRITE_SENT\","
            "\"core\":%u,\"tx\":%llu,\"line\":%llu,"
            "\"bytes\":%llu}\n",
            m_version, static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(segment.line),
            static_cast<unsigned long long>(segment.bytes.size()));
}

void
TCCSequencer::flushBufferedLine(Addr line)
{
    auto it = m_write_buffer.lower_bound(line);
    while (it != m_write_buffer.end() && lineAddress(it->first) == line) {
        const Addr start = it->first;
        Addr next = start;
        std::vector<uint8_t> bytes;
        while (it != m_write_buffer.end() && it->first == next &&
               lineAddress(it->first) == line) {
            bytes.push_back(it->second);
            ++next;
            it = m_write_buffer.erase(it);
        }
        writeThroughBytes(start, bytes.data(), bytes.size());
    }
}

void
TCCSequencer::writeThroughPacket(PacketPtr pkt)
{
    fatal_if(m_overflow_packet || !m_overflow_segments.empty() ||
                 !m_ruby_system->tccCommitOwnedBy(m_version) ||
                 !m_ruby_system->tccNetworkQuiescent(m_version),
             "TCC overflow write requires a free packet slot and drained "
             "network");
    const auto *data = pkt->getConstPtr<uint8_t>();
    unsigned offset = 0;
    while (offset < pkt->getSize()) {
        const Addr address = pkt->getAddr() + offset;
        const Addr line = lineAddress(address);
        const unsigned remaining = pkt->getSize() - offset;
        const unsigned in_line =
            m_ruby_system->getBlockSizeBytes() - (address - line);
        const unsigned size = std::min(remaining, in_line);
        flushBufferedLine(line);
        writeThroughBytes(address, data + offset, size);
        m_write_lines.insert(line);
        offset += size;
    }
    fatal_if(m_overflow_segments.empty(),
             "TCC overflow store produced no Directory write segments");
    m_overflow_packet = pkt;
    m_overflow_segment_index = 0;
    m_overflow_packet_ready = false;
    m_write_through_active = true;
    injectNextOverflowWrite();
    if (m_write_lines.size() > m_tm_max_write_set_lines.value())
        m_tm_max_write_set_lines = m_write_lines.size();
}

void
TCCSequencer::traceBytes(
    const char *event, PacketPtr pkt, const uint8_t *data) const
{
    if (!debug::RubySequencer)
        return;
    const Addr virtual_address = pkt->req->hasVaddr()
        ? pkt->req->getVaddr() : pkt->getAddr();
    for (unsigned i = 0; i < pkt->getSize(); ++i) {
        DPRINTF(RubySequencer,
                "TCC_TRACE {\"event\":\"%s\",\"core\":%u,"
                "\"tx\":%llu,\"addr\":%llu,\"paddr\":%llu,"
                "\"value\":%u}\n",
                event, m_version,
                static_cast<unsigned long long>(m_transaction_serial),
                static_cast<unsigned long long>(virtual_address + i),
                static_cast<unsigned long long>(pkt->getAddr() + i),
                static_cast<unsigned>(data[i]));
    }
}

void
TCCSequencer::tracePacketBytes(const char *event, PacketPtr pkt) const
{
    traceBytes(event, pkt, pkt->getConstPtr<uint8_t>());
}

void
TCCSequencer::traceNonTransactionalStore(
    PacketPtr pkt, const DataBlock &data) const
{
    if (!debug::RubySequencer)
        return;
    const Addr line = lineAddress(pkt->getAddr());
    const unsigned offset = pkt->getAddr() - line;
    const Addr virtual_address = pkt->req->hasVaddr()
        ? pkt->req->getVaddr() : pkt->getAddr();
    for (unsigned i = 0; i < pkt->getSize(); ++i) {
        DPRINTF(RubySequencer,
                "TCC_TRACE {\"event\":\"NON_TX_STORE\",\"core\":%u,"
                "\"addr\":%llu,\"paddr\":%llu,\"value\":%u}\n",
                m_version,
                static_cast<unsigned long long>(virtual_address + i),
                static_cast<unsigned long long>(pkt->getAddr() + i),
                static_cast<unsigned>(data.getData(offset + i, 1)[0]));
    }
}

void
TCCSequencer::markImmediate(PacketPtr pkt)
{
    m_immediate_packets.insert(pkt);
    immediateBackingStoreBypass.insert(pkt);
}

bool
TCCSequencer::consumeImmediateResponse(PacketPtr pkt)
{
    return m_immediate_packets.erase(pkt) != 0;
}

bool
TCCSequencer::consumeBackingStoreBypass(PacketPtr pkt)
{
    const bool immediate = immediateBackingStoreBypass.erase(pkt);
    const bool authoritative =
        protocolAuthoritativeLines.count(lineAddress(pkt->getAddr()));
    return immediate || authoritative;
}

RequestStatus
TCCSequencer::makeRequest(PacketPtr pkt)
{
    // Overflow write-through owns the shared TCC propagation path.  Reject
    // new data requests from other cores until its owner releases the hold;
    // instruction fetch remains outside this data-network gate.
    if (!pkt->req->isInstFetch() &&
        m_ruby_system->tccNetworkHeldByOther(m_version)) {
        m_network_waiting = true;
        ++m_tcc_network_blocked_requests;
        return RequestStatus_BufferFull;
    }

    // The CPU retries the same store only after all Directory memory
    // acknowledgements have returned. Never issue the write a second time.
    if (m_overflow_packet) {
        fatal_if(pkt != m_overflow_packet,
                 "TCC context %u changed its stalled overflow packet",
                 m_version);
        if (!m_overflow_packet_ready)
            return RequestStatus_BufferFull;
        m_overflow_packet = nullptr;
        m_overflow_packet_ready = false;
        m_overflow_segments.clear();
        m_overflow_segment_index = 0;
        tracePacketBytes("STORE", pkt);
        m_tm_write_bytes += pkt->getSize();
        markImmediate(pkt);
        return RequestStatus_Issued;
    }

    if (m_selective_commit_broadcast && pkt->isRead())
        m_ruby_system->tccRegisterSharer(
            lineAddress(pkt->getAddr()), m_version);

    if (!m_tm_active && !pkt->req->isInstFetch() &&
        (pkt->isWrite() || pkt->req->isReadModifyWrite() ||
         pkt->req->isLockedRMW() || pkt->isAtomicOp() ||
         pkt->req->isSwap())) {
        const Addr line = lineAddress(pkt->getAddr());
        for (const auto &[id, sequencer] : s_by_context) {
            if (sequencer != this && sequencer->tccCommitTokenReads(line)) {
                m_compat_write_waiting = true;
                ++m_tcc_compat_write_token_stalls;
                return RequestStatus_BufferFull;
            }
        }
        m_compat_write_waiting = false;
    }

    if (!m_tm_active &&
        (pkt->req->isLockedRMW() || pkt->isAtomicOp() ||
         pkt->req->isSwap())) {
        const Addr line = lineAddress(pkt->getAddr());
        auto owner = s_compat_rmw_owners.find(line);

        // RISC-V AMOs and swaps arrive as one read-modify-write packet.  TCC
        // cache lines are clean, so serialize the operation at the sequencer
        // and discard any local copy before issuing it.  The following RMW
        // then either reads the Directory's buffered latest value or waits for
        // the preceding write to drain, preserving atomicity and freshness.
        if (pkt->isAtomicOp() || pkt->req->isSwap()) {
            if (owner != s_compat_rmw_owners.end() && owner->second != this)
                return RequestStatus_BufferFull;

            const bool acquired = owner == s_compat_rmw_owners.end();
            if (acquired) {
                s_compat_rmw_owners[line] = this;
                if (m_dcache->isTagPresent(line))
                    m_dcache->deallocate(line);
                if (m_icache != m_dcache && m_icache->isTagPresent(line))
                    m_icache->deallocate(line);
            }

            const RequestStatus status = Sequencer::makeRequest(pkt);
            if (acquired && status != RequestStatus_Issued) {
                s_compat_rmw_owners.erase(line);
                for (const auto &entry : s_by_context)
                    entry.second->trySendRetries();
            } else if (status == RequestStatus_Issued) {
                compatibilityWriteLines[pkt] = line;
            }
            return status;
        }

        if (!pkt->isWrite()) {
            assert(pkt->isRead());
            if (owner != s_compat_rmw_owners.end() && owner->second != this)
                return RequestStatus_BufferFull;

            const bool acquired = owner == s_compat_rmw_owners.end();
            if (acquired) {
                s_compat_rmw_owners[line] = this;

                // TCC cache lines are clean/shared.  Discard a potentially
                // stale local copy so the locked read obtains the current
                // authoritative value before the paired locked write.
                if (m_dcache->isTagPresent(line))
                    m_dcache->deallocate(line);
                if (m_icache != m_dcache && m_icache->isTagPresent(line))
                    m_icache->deallocate(line);
            }

            const RequestStatus status = Sequencer::makeRequest(pkt);
            if (acquired && status != RequestStatus_Issued) {
                s_compat_rmw_owners.erase(line);
                for (const auto &entry : s_by_context)
                    entry.second->trySendRetries();
            }
            return status;
        }

        // The write half must retain ownership acquired by the read half.
        if (owner == s_compat_rmw_owners.end() || owner->second != this)
            return RequestStatus_BufferFull;
        const RequestStatus status = Sequencer::makeRequest(pkt);
        if (status == RequestStatus_Issued)
            compatibilityWriteLines[pkt] = lineAddress(pkt->getAddr());
        return status;
    }

    if (!m_tm_active || pkt->req->isInstFetch()) {
        const RequestStatus status = Sequencer::makeRequest(pkt);
        if (status == RequestStatus_Issued &&
            (pkt->isWrite() || pkt->isAtomicOp() || pkt->req->isSwap())) {
            compatibilityWriteLines[pkt] = lineAddress(pkt->getAddr());
        }
        return status;
    }

    fatal_if(m_commit_waiting,
             "Transactional data access after TCOMMIT: core=%u tx=%llu "
             "addr=%#llx",
             m_version,
             static_cast<unsigned long long>(m_transaction_serial),
             static_cast<unsigned long long>(pkt->getAddr()));

    // x86 splits a locked instruction into a read and a write request.  TCC
    // speculates on both halves: the read observes committed data (plus the
    // local write-buffer overlay), and the write stays private until commit.
    // The locked read command requests writable ownership, which the TCC
    // cache protocol deliberately does not provide; issue it as a load.
    if (pkt->req->isLockedRMW() && pkt->isRead() && !pkt->isWrite()) {
        pkt->cmd = MemCmd::ReadReq;
        pkt->req->clearFlags(Request::LOCKED_RMW);
    }

    // RISC-V AMOs arrive as one read-modify-write packet.  Keep the AMO
    // functor attached to the request, but issue the request as a private
    // transactional read.  tccPostBackingStoreAccess() applies the functor
    // after the committed value has been overlaid with the local write buffer
    // and buffers the resulting bytes without exposing them before commit.
    const bool transactional_amo = pkt->isAtomicOp() || pkt->req->isSwap();
    if (transactional_amo) {
        ++m_tm_amo_ops;
        pkt->cmd = MemCmd::ReadReq;
    } else if (pkt->isLLSC()) {
        // The ISA's reservation monitor has already handled the LR/SC pairing
        // before the request reaches the sequencer.  Successful SC requests
        // become ordinary private TCC stores; a failed SC never reaches here.
        // LR becomes an ordinary private TCC load with read-set validation.
        if (pkt->isWrite()) {
            ++m_tm_sc_ops;
            pkt->cmd = MemCmd::WriteReq;
            // TimingSimpleCPU uses this field for the architectural SC
            // success result.  Bypassing Store_Conditional at Ruby means the
            // normal Sequencer path will not populate it for us.
            pkt->req->setExtraData(1);
        } else {
            ++m_tm_lr_ops;
            pkt->cmd = MemCmd::ReadReq;
        }
        pkt->req->clearFlags(Request::LLSC);
    }

    // A remote violation can arrive while TimingSimpleCPU has a data packet
    // in its retry path.  Drain that one old-path packet speculatively, then
    // discard it at the safe-point abort; never acquire overflow permission
    // or write through for a transaction already marked for rollback.
    const bool draining_doomed_request = m_doomed && m_eager_conflict_abort;
    fatal_if(draining_doomed_request && m_write_overflowed,
             "TCC doomed transaction held irreversible write-through state");

    // Once the logical transaction reaches its retry limit, acquire the
    // global commit token before the first data access.  The token is retained
    // through execution and commit, so no other transactional commit can
    // invalidate this recovery attempt's read set.
    if (!draining_doomed_request && m_retry_bound_recovery_active &&
        !m_retry_bound_recovery_token_acquired) {
        if (!m_retry_bound_recovery_token_request_seen) {
            m_retry_bound_recovery_token_request_seen = true;
            m_retry_bound_recovery_token_request_tick = curTick();
        }
        if (!acquireForRetryBoundRecovery()) {
            m_retry_bound_recovery_waiting = true;
            ++m_tcc_retry_bound_recovery_acquire_stalls;
            return RequestStatus_BufferFull;
        }
        m_retry_bound_recovery_waiting = false;
    }

    const bool read_overflow = pkt->isRead() && readWouldOverflow(pkt->getAddr());
    const bool write_byte_overflow =
        pkt->isWrite() && writeBytesWouldOverflow(pkt);
    const bool write_line_overflow =
        pkt->isWrite() && writeLinesWouldOverflow(pkt);
    const bool write_overflow = write_byte_overflow || write_line_overflow;
    if ((read_overflow || write_overflow) && !draining_doomed_request) {
        if (!acquireForOverflow()) {
            m_overflow_waiting = true;
            return RequestStatus_BufferFull;
        }
        m_overflow_waiting = false;
        if (read_overflow) {
            m_read_overflowed = true;
            ++m_tcc_read_overflows;
        }
        if (write_overflow) {
            const bool first_write_overflow = !m_write_overflowed;
            if (first_write_overflow) {
                m_ruby_system->tccBeginNetworkHold(m_version);
                if (!m_ruby_system->tccNetworkQuiescent(m_version)) {
                    m_overflow_waiting = true;
                    ++m_tcc_write_through_stalls;
                    scheduleOverflowQuiescenceRetry();
                    return RequestStatus_BufferFull;
                }
                bool stale = m_doomed;
                for (const auto &[line, version] : m_read_versions)
                    stale |= m_ruby_system->tccVersion(line) != version;
                for (const auto &[line, version] : m_read_victim)
                    stale |= m_ruby_system->tccVersion(line) != version;
                if (stale) {
                    tmAbort(true);
                    pseudo_inst::scheduleTmConflictRestart(m_version, false);
                    return RequestStatus_BufferFull;
                }
                m_write_overflowed = true;
                ++m_tcc_write_overflows;
            }
            if (write_byte_overflow) {
                m_write_byte_overflowed = true;
                ++m_tcc_write_byte_overflows;
            }
            if (write_line_overflow) {
                m_write_line_overflowed = true;
                ++m_tcc_write_line_overflows;
            }
        }
    }

    if (pkt->isWrite()) {
        if (m_write_overflowed &&
            !m_ruby_system->tccNetworkQuiescent(m_version)) {
            m_overflow_waiting = true;
            ++m_tcc_write_through_stalls;
            scheduleOverflowQuiescenceRetry();
            return RequestStatus_BufferFull;
        }
        if (m_write_overflowed) {
            writeThroughPacket(pkt);
            return RequestStatus_BufferFull;
        } else {
            bufferStore(pkt);
        }
        markImmediate(pkt);
        return RequestStatus_Issued;
    }

    if (pkt->isRead()) {
        rememberReadVersion(pkt->getAddr());
        if (loadFullyBuffered(pkt)) {
            markImmediate(pkt);
            return RequestStatus_Issued;
        }

        /*
         * gem5 represents the read half of an x86 memory RMW (for example,
         * `add [mem], 1`) as RMW_Read with a secondary ST request.  The base
         * Sequencer therefore sends that read through a write-permission path.
         * TCC must not expose any write before commit: issue the read half as
         * an ordinary load, then let the later write packet enter the private
         * transaction write buffer above.
         */
        if (pkt->req->isReadModifyWrite()) {
            if (!hasOutstandingCapacity())
                return RequestStatus_BufferFull;

            const Addr line = lineAddress(pkt->getAddr());
            if (m_controller->isBlocked(line))
                return RequestStatus_Aliased;

            const RequestStatus status = insertRequest(
                pkt, RubyRequestType_LD, RubyRequestType_LD);
            if (status != RequestStatus_Ready &&
                status != RequestStatus_Aliased) {
                return status;
            }
            if (status != RequestStatus_Aliased)
                issueRequest(pkt, RubyRequestType_LD);
            return RequestStatus_Issued;
        }
    }

    return Sequencer::makeRequest(pkt);
}

void
TCCSequencer::tccPostDataAccess(
    PacketPtr pkt, DataBlock &data, bool llsc_success)
{
    if (!m_tm_active && pkt->isWrite()) {
        // A failed store-conditional did not modify the DataBlock.
        if (pkt->isLLSC() && !llsc_success)
            return;

        // The updated DataBlock is carried by TCC-cache.sm's WRITE message
        // through Directory state W and the real memory request queue.  Do not
        // bypass Ruby with a functional physical-memory write here.
        const Addr line = lineAddress(pkt->getAddr());
        compatibilityWriteLines.erase(pkt);
        m_ruby_system->tccBumpVersion(line);
        ++m_tcc_foreign_write_events;
        for (const auto &[id, sequencer] : s_by_context) {
            if (sequencer != this)
                sequencer->tccObserveForeignWrite(line);
        }
        for (const auto &[id, sequencer] : s_by_context) {
            if (sequencer != this)
                sequencer->tccNotifyCommitReady();
        }
        // This callback runs only after the successful Ruby write has updated
        // the DataBlock.  It is therefore the nontransactional store's trace
        // linearization point; tracing in makeRequest() would record writes
        // that could still stall or fail.
        traceNonTransactionalStore(pkt, data);

        if (pkt->req->isLockedRMW() || pkt->isAtomicOp() ||
            pkt->req->isSwap()) {
            const Addr line = lineAddress(pkt->getAddr());
            auto owner = s_compat_rmw_owners.find(line);
            fatal_if(owner == s_compat_rmw_owners.end() ||
                     owner->second != this,
                     "Compatibility RMW completed without global ownership");
            s_compat_rmw_owners.erase(owner);
            for (const auto &entry : s_by_context)
                entry.second->trySendRetries();
        }
    }
}

void
TCCSequencer::tccPostBackingStoreAccess(PacketPtr pkt)
{
    if (m_tm_active && pkt->isRead() && !pkt->req->isInstFetch()) {
        // Merge private bytes after RubyPort has refilled committed memory.
        overlayBufferedBytes(pkt);
        if (pkt->req->isAtomic()) {
            uint8_t *packet_data = pkt->getPtr<uint8_t>();
            std::vector<uint8_t> old_data(packet_data,
                                          packet_data + pkt->getSize());
            (*(pkt->getAtomicOp()))(packet_data);
            std::vector<uint8_t> updated(packet_data,
                                         packet_data + pkt->getSize());
            std::memcpy(packet_data, old_data.data(), pkt->getSize());
            bufferStoreBytes(pkt, updated.data(), pkt->getSize(),
                             "AMO_STORE");
        }
        tracePacketBytes("LOAD", pkt);
    }
}

void
TCCSequencer::tccFunctionalWrite(PacketPtr pkt)
{
    // SE syscalls use this path after the I/O gate has obtained permission.
    // gem5 also uses functional writes to populate a file-backed mmap page
    // on its first load, even while the transaction is still speculative.
    // That page fill is not a guest store or an irreversible syscall, so it
    // must remain possible before the transaction acquires the token.

    // Keep Ruby copies and pending messages coherent with the syscall's
    // physical-memory write.  A later partial-line transaction commit must
    // not overwrite bytes that this syscall has just changed.
    // Ruby's functional write may turn its packet into a response.  Keep the
    // original packet untouched so its caller and physmem perform the normal
    // functional-access response handling exactly once.
    Packet mirror(pkt->req, MemCmd::WriteReq);
    mirror.dataStatic(pkt->getPtr<uint8_t>());
    fatal_if(!m_ruby_system->functionalWrite(&mirror),
             "TCC functional write failed at address %#llx",
             static_cast<unsigned long long>(pkt->getAddr()));
    const Addr line = lineAddress(pkt->getAddr());
    m_ruby_system->tccBumpVersion(line);
    if (m_tm_active) {
        auto read = m_read_versions.find(line);
        if (read != m_read_versions.end())
            read->second = m_ruby_system->tccVersion(line);
        auto victim = m_read_victim.find(line);
        if (victim != m_read_victim.end())
            victim->second = m_ruby_system->tccVersion(line);
    }
    ++m_tcc_foreign_write_events;
    for (const auto &[id, sequencer] : s_by_context) {
        if (sequencer != this)
            sequencer->tccObserveForeignWrite(line);
    }
}

void
TCCSequencer::tccPostFunctionalRead(PacketPtr pkt)
{
    // Functional reads also serve non-syscall operations such as loading and
    // translation.  Only an I/O-serialized transaction may expose its own
    // private bytes to a host-emulated syscall.
    if (!m_tm_active || !m_commit_token_acquired)
        return;
    // A syscall's pointer argument may refer to bytes written earlier in
    // this transaction.  Keep those bytes private, but let this core's SE
    // syscall observe them, just as a transactional load would.
    overlayBufferedBytes(pkt);
}

bool
TCCSequencer::tmBegin()
{
    if (!m_ruby_system->tmEnabled() || m_tm_active || !empty())
        return false;
    fatal_if(m_fifo_queue_active || m_fifo_admission_valid ||
                 m_fifo_idle_head_deadline_armed ||
                 m_fifo_handoff_deadline_armed || m_token_hold_active ||
                 m_logical_execution_deadline_armed ||
                 m_logical_execution_deadline_start_tick ||
                 m_logical_terminal_pretoken_deadline_armed ||
                 m_logical_terminal_pretoken_deadline_start_tick,
             "TCC context %u began with stale arbiter state", m_version);
    m_tm_active = true;
    m_doomed = false;
    m_doomed_by_conflict = false;
    m_commit_waiting = false;
    m_commit_service_wait_active = false;
    m_commit_token_acquired = false;
    m_overflow_serialized = false;
    m_io_serialized = false;
    m_retry_bound_recovery_active = m_enforce_retry_abort_bound &&
        m_logical_retry_aborts >= m_bound_retry_aborts;
    m_retry_bound_recovery_token_acquired = false;
    m_retry_bound_recovery_waiting = false;
    m_retry_bound_recovery_token_request_seen = false;
    m_retry_bound_recovery_commit_seen = false;
    m_retry_bound_recovery_token_request_tick = 0;
    m_retry_bound_recovery_token_acquire_tick = 0;
    m_retry_bound_recovery_commit_tick = 0;
    if (m_retry_bound_recovery_active)
        ++m_tcc_retry_bound_recovery_activations;
    m_overflow_waiting = false;
    m_read_overflowed = false;
    m_write_overflowed = false;
    fatal_if(m_overflow_packet || !m_overflow_segments.empty() ||
                 m_overflow_segment_inflight || m_overflow_packet_ready,
             "TCC context %u began with a stale overflow memory request",
             m_version);
    m_write_through_active = false;
    m_write_byte_overflowed = false;
    m_write_line_overflowed = false;
    m_ordered = false;
    m_commit_packet_ready = false;
    m_commit_packet_bytes = 0;
    m_commit_data_prepared = false;
    m_test_pretoken_delay_active = false;
    m_test_pretoken_delay_consumed = false;
    m_prepared_commit_sequence = 0;
    m_prepared_packet_bytes = 0;
    m_commit_data_sent = false;
    m_commit_data_source_retry_scheduled = false;
    m_commit_data_prepare_wait_active = false;
    m_commit_prepare_waiting_for_owner = false;
    m_commit_data_source_retry_serial = 0;
    m_commit_data_prepare_wait_start_tick = 0;
    m_commit_publish_sent = false;
    m_commit_release_sent = false;
    m_commit_install_wait_active = false;
    m_commit_l1_publish_wait_active = false;
    m_commit_data_acks_pending = 0;
    m_commit_install_acks_pending = 0;
    m_commit_publish_acks_pending = 0;
    m_commit_release_acks_pending = 0;
    m_commit_data_order = 0;
    m_commit_data_wait_start_tick = 0;
    m_commit_publish_wait_start_tick = 0;
    m_commit_release_wait_start_tick = 0;
    m_commit_install_completion_tick = 0;
    m_commit_l1_publish_completion_tick = 0;
    m_execution_phase_active = true;
    m_token_wait_active = false;
    m_token_hold_active = false;
    m_packet_wait_active = false;
    m_fifo_queue_active = false;
    m_fifo_admission_valid = false;
    m_fifo_idle_head_admission = false;
    m_fifo_idle_head_deadline_armed = false;
    m_fifo_handoff_deadline_armed = false;
    m_fifo_handoff_from_token_release = false;
    m_fifo_head_transfer_seen = false;
    m_token_wait_start_tick = 0;
    m_token_hold_start_tick = 0;
    m_packet_wait_start_tick = 0;
    m_fifo_enqueue_tick = 0;
    m_fifo_grant_ready_tick = 0;
    m_fifo_admission_tick = 0;
    m_fifo_idle_head_deadline_admission_tick = 0;
    m_fifo_handoff_deadline_start_tick = 0;
    m_fifo_requests_ahead = 0;
    m_token_blocker_context = -1;
    m_token_blocker_transaction = 0;
    m_token_blocker_start_tick = 0;
    m_retry_priority_blocker_context = -1;
    m_retry_priority_blocker_transaction = 0;
    m_retry_priority_budget_exhausted = false;
    m_retry_priority_consumed_cycles = 0;
    m_current_packet_wait_cycles = 0;
    m_current_collect_wait_cycles = 0;
    m_current_install_wait_cycles = 0;
    m_current_l1_publish_wait_cycles = 0;
    m_current_publish_wait_cycles = 0;
    m_current_release_wait_cycles = 0;
    m_commit_control_gap = CommitControlGap::None;
    m_commit_control_gap_start_tick = 0;
    m_current_control_gap_cycles = 0;
    m_current_data_source_waits = 0;
    m_current_commit_prepare_failures = 0;
    m_commit_service_wait_start_tick = 0;
    m_transaction_timestamp = m_ruby_system->tccAllocateTimestamp();
    fatal_if(m_transaction_serial == std::numeric_limits<uint64_t>::max(),
             "TCC transaction serial space exhausted");
    ++m_transaction_serial;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"BEGIN\",\"core\":%u,\"tx\":%llu}\n",
            m_version, static_cast<unsigned long long>(m_transaction_serial));
    m_begin_tick = curTick();
    m_begin_instruction = currentInstructionCount();
    startLogicalResponseAttempt();
    armLogicalExecutionDeadline();
    m_conflict_recorded_this_transaction = false;
    m_read_versions.clear();
    m_read_victim.clear();
    m_write_buffer.clear();
    m_write_lines.clear();
    m_prepared_commit_lines.clear();
    m_prepared_commit_versions.clear();
    ++m_tm_begins;
    validateTransactionState("tmBegin");
    return true;
}

bool
TCCSequencer::tmBeginOrdered(uint64_t sequence, uint64_t phase)
{
    if (!tmBegin())
        return false;
    m_ordered = true;
    m_sequence = sequence;
    m_phase = phase;
    m_ruby_system->tccRegisterOrdered(sequence, phase);
    return true;
}

bool
TCCSequencer::tmBeginPhase()
{
    // Sequence 1 denotes the per-thread phase stream.  The global ordered
    // gate uses phase to ensure every earlier phase has finished.
    return tmBeginOrdered(1, m_thread_phase);
}

void
TCCSequencer::tmAdvancePhase()
{
    fatal_if(m_tm_active, "TCC phase barrier reached inside a transaction");
    fatal_if(m_thread_phase == std::numeric_limits<uint64_t>::max(),
             "TCC phase number overflow");
    ++m_thread_phase;
}

void
TCCSequencer::finishCommitWait(bool committed)
{
    if (!m_commit_waiting)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_attempt_tick));
    m_tm_commit_wait_cycles += cycles;
    if (cycles > m_tm_max_commit_wait_cycles.value())
        m_tm_max_commit_wait_cycles = cycles;
    ++m_tm_commit_wait_transactions;
    m_tm_commit_wait_distribution.sample(cycles);
    if (m_fifo_end_to_end_bound_check) {
        m_tcc_configured_idle_head_to_grant_bound_cycles =
            m_bound_idle_head_to_grant_cycles;
        const uint64_t bound = fifoEndToEndBoundCycles();
        m_tcc_configured_fifo_e2e_bound_cycles = bound;
        if (!committed) {
            if (m_fifo_admission_valid)
                ++m_tcc_fifo_e2e_bound_abort_exclusions;
        } else {
            if (m_retry_bound_recovery_token_acquired) {
                ++m_tcc_fifo_e2e_bound_retry_recovery_exclusions;
            } else if (m_overflow_serialized) {
                ++m_tcc_fifo_e2e_bound_overflow_exclusions;
            } else if (m_ordered) {
                ++m_tcc_fifo_e2e_bound_ordered_exclusions;
            } else {
                fatal_if(!m_fifo_admission_valid,
                         "TCC context %u transaction %llu committed without "
                         "a recorded FIFO admission",
                         m_version,
                         static_cast<unsigned long long>(
                             m_transaction_serial));
                if (m_fifo_head_transfer_seen) {
                    ++m_tcc_fifo_e2e_bound_head_transfer_exclusions;
                } else if (m_test_pretoken_delay_consumed) {
                    ++m_tcc_fifo_e2e_bound_test_gate_exclusions;
                } else if (m_fifo_admission_tick !=
                           m_commit_attempt_tick) {
                    ++m_tcc_fifo_e2e_bound_preadmission_exclusions;
                } else {
                    const uint64_t e2e_cycles = static_cast<uint64_t>(
                        ticksToCycles(curTick() - m_fifo_admission_tick));
                    ++m_tcc_fifo_e2e_bound_checks;
                    if (e2e_cycles >
                        m_tcc_max_checked_fifo_e2e_cycles.value()) {
                        m_tcc_max_checked_fifo_e2e_cycles = e2e_cycles;
                    }
                    if (e2e_cycles > bound) {
                        ++m_tcc_fifo_e2e_bound_violations;
                        warn("TCC context %u transaction %llu FIFO "
                             "admission-to-terminal latency %llu cycles "
                             "exceeds configured end-to-end bound %llu "
                             "cycles",
                             m_version,
                             static_cast<unsigned long long>(
                                 m_transaction_serial),
                             static_cast<unsigned long long>(e2e_cycles),
                             static_cast<unsigned long long>(bound));
                    }
                }
            }
        }
    }
    m_commit_waiting = false;
}

void
TCCSequencer::finishCommitServiceWait(bool committed)
{
    if (!m_commit_service_wait_active)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_service_wait_start_tick));
    m_tcc_commit_service_wait_cycles += cycles;
    if (cycles > m_tcc_max_commit_service_wait_cycles.value())
        m_tcc_max_commit_service_wait_cycles = cycles;
    ++m_tcc_commit_service_wait_transactions;
    if (m_fifo_wcl_bound_check && committed) {
        m_tcc_configured_release_to_grant_bound_cycles =
            m_bound_release_to_grant_cycles;
        const uint64_t bound = fifoWclBoundCycles();
        m_tcc_configured_fifo_wcl_bound_cycles = bound;
        if (m_retry_bound_recovery_token_acquired) {
            ++m_tcc_fifo_wcl_bound_retry_recovery_exclusions;
        } else if (m_overflow_serialized) {
            ++m_tcc_fifo_wcl_bound_overflow_exclusions;
        } else if (m_ordered) {
            ++m_tcc_fifo_wcl_bound_ordered_exclusions;
        } else {
            ++m_tcc_fifo_wcl_bound_checks;
            if (cycles > m_tcc_max_checked_fifo_wcl_cycles.value())
                m_tcc_max_checked_fifo_wcl_cycles = cycles;
            if (cycles > bound) {
                ++m_tcc_fifo_wcl_bound_violations;
                warn("TCC context %u transaction %llu ready-to-finish "
                     "service wait %llu "
                     "cycles exceeds configured FIFO WCL_bound %llu cycles",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(cycles),
                     static_cast<unsigned long long>(bound));
            }
        }
    }
    m_commit_service_wait_active = false;
    m_commit_service_wait_start_tick = 0;
}

void
TCCSequencer::finishTimestampOrderWait()
{
    if (!m_timestamp_order_wait_active)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_timestamp_order_wait_start_tick));
    m_tcc_timestamp_wait_cycles += cycles;
    if (cycles > m_tcc_timestamp_max_wait_cycles.value())
        m_tcc_timestamp_max_wait_cycles = cycles;
    ++m_tcc_timestamp_wait_transactions;
    m_timestamp_order_wait_active = false;
}

void
TCCSequencer::finishConflictCommitDeferral()
{
    if (!m_conflict_commit_deferral_active)
        return;
    m_tcc_conflict_commit_deferral_cycles += static_cast<uint64_t>(
        ticksToCycles(curTick() - m_conflict_commit_deferral_start_tick));
    m_conflict_commit_deferral_active = false;
}

void
TCCSequencer::finishRetryPriorityDeferral()
{
    if (!m_retry_priority_deferral_active)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_retry_priority_deferral_start_tick));
    m_tcc_retry_priority_deferral_cycles += cycles;
    m_retry_priority_consumed_cycles += cycles;
    if (m_retry_priority_consumed_cycles >
        m_tcc_retry_priority_max_deferral_cycles.value()) {
        m_tcc_retry_priority_max_deferral_cycles =
            m_retry_priority_consumed_cycles;
        if (m_retry_priority_blocker_context >= 0) {
            m_tcc_retry_priority_max_blocker_context =
                m_retry_priority_blocker_context;
            m_tcc_retry_priority_max_blocker_transaction =
                m_retry_priority_blocker_transaction;
        }
    }
    m_retry_priority_deferral_active = false;
    m_retry_priority_budget_exhausted =
        m_retry_priority_consumed_cycles >= m_retry_priority_max_cycles;
    m_retry_priority_blocker_context = -1;
    m_retry_priority_blocker_transaction = 0;
}

void
TCCSequencer::finishExecutionPhase()
{
    if (!m_execution_phase_active)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_begin_tick));
    m_tcc_execution_cycles += cycles;
    if (cycles > m_tcc_max_execution_cycles.value())
        m_tcc_max_execution_cycles = cycles;
    ++m_tcc_execution_attempts;
    m_tcc_execution_cycle_distribution.sample(cycles);
    m_execution_phase_active = false;
}

void
TCCSequencer::finishRetryBoundRecoveryTiming(bool committed)
{
    if (!m_retry_bound_recovery_active)
        return;
    if (!committed) {
        ++m_tcc_retry_recovery_timing_abort_exclusions;
        return;
    }
    if (!m_retry_bound_recovery_token_acquired) {
        ++m_tcc_retry_recovery_no_early_token_exclusions;
        return;
    }

    fatal_if(!m_retry_bound_recovery_token_request_seen ||
                 !m_retry_bound_recovery_commit_seen,
             "TCC context %u committed recovery transaction %llu without "
             "complete timing markers", m_version,
             static_cast<unsigned long long>(m_transaction_serial));
    const Tick terminal_tick = curTick();
    fatal_if(m_retry_bound_recovery_token_request_tick < m_begin_tick ||
                 m_retry_bound_recovery_token_acquire_tick <
                     m_retry_bound_recovery_token_request_tick ||
                 m_retry_bound_recovery_commit_tick <
                     m_retry_bound_recovery_token_acquire_tick ||
                 terminal_tick < m_retry_bound_recovery_commit_tick,
             "TCC context %u recovery transaction %llu has unordered timing "
             "markers", m_version,
             static_cast<unsigned long long>(m_transaction_serial));

    const Tick pretoken_ticks =
        m_retry_bound_recovery_token_request_tick - m_begin_tick;
    const Tick token_wait_ticks =
        m_retry_bound_recovery_token_acquire_tick -
        m_retry_bound_recovery_token_request_tick;
    const Tick execution_ticks =
        m_retry_bound_recovery_commit_tick -
        m_retry_bound_recovery_token_acquire_tick;
    const Tick commit_ticks =
        terminal_tick - m_retry_bound_recovery_commit_tick;
    const Tick total_ticks = terminal_tick - m_begin_tick;

    ++m_tcc_retry_recovery_phase_accounting_checks;
    if (pretoken_ticks + token_wait_ticks + execution_ticks + commit_ticks !=
        total_ticks) {
        ++m_tcc_retry_recovery_phase_accounting_violations;
        fatal("TCC context %u recovery transaction %llu phase accounting "
              "does not equal TSTART-to-terminal time", m_version,
              static_cast<unsigned long long>(m_transaction_serial));
    }

    const uint64_t pretoken =
        static_cast<uint64_t>(ticksToCycles(pretoken_ticks));
    const uint64_t token_wait =
        static_cast<uint64_t>(ticksToCycles(token_wait_ticks));
    const uint64_t execution =
        static_cast<uint64_t>(ticksToCycles(execution_ticks));
    const uint64_t commit =
        static_cast<uint64_t>(ticksToCycles(commit_ticks));
    const uint64_t total =
        static_cast<uint64_t>(ticksToCycles(total_ticks));

    m_tcc_retry_recovery_pretoken_cycles += pretoken;
    m_tcc_retry_recovery_token_wait_cycles += token_wait;
    m_tcc_retry_recovery_execution_cycles += execution;
    m_tcc_retry_recovery_commit_cycles += commit;
    m_tcc_retry_recovery_total_cycles += total;
    if (pretoken > m_tcc_max_retry_recovery_pretoken_cycles.value())
        m_tcc_max_retry_recovery_pretoken_cycles = pretoken;
    if (token_wait > m_tcc_max_retry_recovery_token_wait_cycles.value())
        m_tcc_max_retry_recovery_token_wait_cycles = token_wait;
    if (execution > m_tcc_max_retry_recovery_execution_cycles.value())
        m_tcc_max_retry_recovery_execution_cycles = execution;
    if (commit > m_tcc_max_retry_recovery_commit_cycles.value())
        m_tcc_max_retry_recovery_commit_cycles = commit;
    if (total > m_tcc_max_retry_recovery_total_cycles.value())
        m_tcc_max_retry_recovery_total_cycles = total;
    ++m_tcc_retry_recovery_timing_samples;

    if (m_retry_recovery_timing_check) {
        auto check_phase = [this](
            const char *name, uint64_t actual, uint64_t bound,
            statistics::Scalar &violations) {
            ++m_tcc_retry_recovery_phase_bound_checks;
            if (actual > bound) {
                ++m_tcc_retry_recovery_phase_bound_violations;
                ++violations;
                warn("TCC context %u recovery transaction %llu %s phase "
                     "%llu cycles exceeds configured bound %llu cycles",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     name, static_cast<unsigned long long>(actual),
                     static_cast<unsigned long long>(bound));
            }
        };
        check_phase("pre-token", pretoken,
                    m_bound_recovery_pretoken_cycles,
                    m_tcc_retry_recovery_pretoken_bound_violations);
        check_phase("token-wait", token_wait,
                    m_bound_recovery_token_wait_cycles,
                    m_tcc_retry_recovery_token_wait_bound_violations);
        check_phase("protected-execution", execution,
                    m_bound_recovery_execution_cycles,
                    m_tcc_retry_recovery_execution_bound_violations);
        check_phase("commit-service", commit,
                    m_bound_recovery_commit_cycles,
                    m_tcc_retry_recovery_commit_bound_violations);

        uint64_t total_bound = checkedBoundAdd(
            m_bound_recovery_pretoken_cycles,
            m_bound_recovery_token_wait_cycles,
            "recovery pre-token + token-wait bounds");
        total_bound = checkedBoundAdd(
            total_bound, m_bound_recovery_execution_cycles,
            "recovery pre-token/wait + execution bounds");
        total_bound = checkedBoundAdd(
            total_bound, m_bound_recovery_commit_cycles,
            "recovery phase bound sum");
        ++m_tcc_retry_recovery_total_bound_checks;
        if (total > total_bound) {
            ++m_tcc_retry_recovery_total_bound_violations;
            warn("TCC context %u recovery transaction %llu total latency "
                 "%llu cycles exceeds configured phase-sum bound %llu "
                 "cycles", m_version,
                 static_cast<unsigned long long>(m_transaction_serial),
                 static_cast<unsigned long long>(total),
                 static_cast<unsigned long long>(total_bound));
        }
    }

    DPRINTF(RubySequencer,
            "TCC_RECOVERY_TIMING core=%u tx=%llu pretoken=%llu wait=%llu "
            "execution=%llu commit=%llu total=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(pretoken),
            static_cast<unsigned long long>(token_wait),
            static_cast<unsigned long long>(execution),
            static_cast<unsigned long long>(commit),
            static_cast<unsigned long long>(total));
}

void
TCCSequencer::finishTokenBlockerSegment()
{
    if (m_token_blocker_context < 0)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_token_blocker_start_tick));
    m_tcc_token_blocker_wait_cycles += cycles;
    if (cycles > m_tcc_max_token_blocker_wait_cycles.value()) {
        m_tcc_max_token_blocker_wait_cycles = cycles;
        m_tcc_max_token_blocker_context = m_token_blocker_context;
        m_tcc_max_token_blocker_transaction = m_token_blocker_transaction;
    }
    m_token_blocker_context = -1;
    m_token_blocker_transaction = 0;
    m_token_blocker_start_tick = 0;
}

void
TCCSequencer::recordTokenBlocker(int64_t blocker)
{
    if (blocker < 0) {
        ++m_tcc_unknown_token_blocker_observations;
        finishTokenBlockerSegment();
        return;
    }

    ++m_tcc_token_blocker_observations;
    auto *sequencer = m_ruby_system->getTCCSequencer(
        static_cast<uint32_t>(blocker));
    const uint64_t blocker_tx = sequencer ? sequencer->tmTransactionSerial() : 0;
    if (m_token_blocker_context == blocker &&
        m_token_blocker_transaction == blocker_tx) {
        return;
    }
    if (m_token_blocker_context >= 0) {
        ++m_tcc_token_blocker_switches;
        finishTokenBlockerSegment();
    }
    m_token_blocker_context = blocker;
    m_token_blocker_transaction = blocker_tx;
    m_token_blocker_start_tick = curTick();
    DPRINTF(RubySequencer,
            "TCC_BLOCKER waiter_core=%u waiter_tx=%llu stage=token "
            "blocker_core=%lld blocker_tx=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<long long>(blocker),
            static_cast<unsigned long long>(blocker_tx));
}

void
TCCSequencer::finishTokenWait()
{
    if (!m_token_wait_active)
        return;
    finishTokenBlockerSegment();
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_token_wait_start_tick));
    m_tcc_token_wait_cycles += cycles;
    if (cycles > m_tcc_max_token_wait_cycles.value())
        m_tcc_max_token_wait_cycles = cycles;
    ++m_tcc_token_wait_transactions;
    m_tcc_token_wait_cycle_distribution.sample(cycles);
    m_token_wait_active = false;
    m_token_wait_start_tick = 0;
}

TCCSequencer::TokenHoldBudget
TCCSequencer::tokenHoldBudget() const
{
    const uint64_t lines = m_write_set_capacity;
    const uint64_t cores = m_ruby_system->tccSequencerCount();
    fatal_if(!cores, "TCC token-hold bound requires a registered sequencer");

    const uint64_t bytes_per_line = checkedBoundAdd(
        m_ruby_system->getBlockSizeBytes(), sizeof(Addr),
        "commit-packet bytes per line");
    const uint64_t packet_bytes = checkedBoundMultiply(
        lines, bytes_per_line, "commit-packet capacity");
    TokenHoldBudget budget;
    budget.packet =
        m_ruby_system->tccCommitPacketSerializationCycles(packet_bytes);
    budget.collect = checkedBoundMultiply(
        lines, m_bound_collect_cycles_per_line, "collect service");
    budget.install = checkedBoundMultiply(
        lines, m_bound_install_cycles_per_line, "directory install service");
    const uint64_t l1_messages = checkedBoundMultiply(
        lines, cores, "L1 acknowledgement count");
    budget.l1Publish = checkedBoundMultiply(
        l1_messages, m_bound_l1_ack_cycles_per_message,
        "L1 publication service");
    budget.publish = std::max(budget.install, budget.l1Publish);
    budget.release = checkedBoundMultiply(
        lines, m_bound_release_cycles_per_line, "atomic release service");
    budget.control = m_bound_control_cycles;

    budget.total = budget.packet;
    budget.total = checkedBoundAdd(
        budget.total, budget.collect, "collect phase");
    budget.total = checkedBoundAdd(
        budget.total, budget.publish, "parallel publish phase");
    budget.total = checkedBoundAdd(
        budget.total, budget.release, "release phase");
    budget.total = checkedBoundAdd(
        budget.total, budget.control, "fixed control margin");
    return budget;
}

uint64_t
TCCSequencer::tokenHoldBoundCycles() const
{
    return tokenHoldBudget().total;
}

const char *
TCCSequencer::protectedServicePhaseName(ProtectedServicePhase phase)
{
    switch (phase) {
      case ProtectedServicePhase::None: return "control";
      case ProtectedServicePhase::Packet: return "packet";
      case ProtectedServicePhase::Collect: return "collect";
      case ProtectedServicePhase::Publish: return "publish";
      case ProtectedServicePhase::Release: return "release";
    }
    return "unknown";
}

void
TCCSequencer::armProtectedTokenDeadline()
{
    if (!m_fail_stop_protected_service_deadlines || !m_commit_waiting ||
        m_retry_bound_recovery_active || m_overflow_serialized) {
        return;
    }
    fatal_if(m_protected_token_deadline_armed || !m_tm_active ||
                 !m_commit_token_acquired || !m_token_hold_active ||
                 !m_ruby_system->tccCommitOwnedBy(m_version),
             "TCC context %u armed a protected token deadline without "
             "owning an ordinary commit", m_version);
    fatal_if(m_protected_token_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted protected token deadline generations",
             m_version);

    m_protected_token_deadline_armed = true;
    m_protected_token_deadline_start_tick = m_token_hold_start_tick;
    const uint64_t generation = ++m_protected_token_deadline_generation;
    const uint64_t serial = m_transaction_serial;
    const Tick start = m_token_hold_start_tick;
    const uint64_t bound = tokenHoldBoundCycles();
    ++m_tcc_protected_token_deadline_arms;
    const uint64_t delay = checkedBoundAdd(
        bound, 1, "protected token service deadline edge");
    schedule(new EventFunctionWrapper(
        [this, generation, serial, start, bound] {
            if (!m_protected_token_deadline_armed ||
                generation != m_protected_token_deadline_generation) {
                ++m_tcc_protected_token_deadline_stale_events;
                return;
            }
            fatal_if(!m_tm_active || !m_token_hold_active ||
                         !m_commit_token_acquired ||
                         !m_ruby_system->tccCommitOwnedBy(m_version) ||
                         m_transaction_serial != serial ||
                         m_protected_token_deadline_start_tick != start,
                     "TCC context %u protected token deadline lost its "
                     "transaction or owner", m_version);
            const uint64_t elapsed = static_cast<uint64_t>(
                ticksToCycles(curTick() - start));
            fatal_if(elapsed <= bound,
                     "TCC context %u protected token deadline fired early",
                     m_version);
            fatal("TCC protected token service deadline miss: core=%u "
                  "tx=%llu phase=%s elapsed=%llu bound=%llu "
                  "data_acks=%llu install_acks=%llu publish_acks=%llu "
                  "release_acks=%llu", m_version,
                  static_cast<unsigned long long>(serial),
                  protectedServicePhaseName(m_protected_service_phase),
                  static_cast<unsigned long long>(elapsed),
                  static_cast<unsigned long long>(bound),
                  static_cast<unsigned long long>(m_commit_data_acks_pending),
                  static_cast<unsigned long long>(
                      m_commit_install_acks_pending),
                  static_cast<unsigned long long>(
                      m_commit_publish_acks_pending),
                  static_cast<unsigned long long>(
                      m_commit_release_acks_pending));
        }, "TCC protected token service deadline"),
        clockEdge(Cycles(delay)));
}

void
TCCSequencer::retireProtectedTokenDeadline(bool committed)
{
    if (!m_protected_token_deadline_armed)
        return;
    fatal_if(!m_fail_stop_protected_service_deadlines ||
                 !m_token_hold_active ||
                 m_protected_token_deadline_start_tick !=
                     m_token_hold_start_tick,
             "TCC context %u retired an invalid protected token deadline",
             m_version);
    const uint64_t elapsed = static_cast<uint64_t>(ticksToCycles(
        curTick() - m_protected_token_deadline_start_tick));
    if (committed) {
        fatal_if(m_protected_service_phase != ProtectedServicePhase::None,
                 "TCC context %u committed with an active protected %s phase",
                 m_version,
                 protectedServicePhaseName(m_protected_service_phase));
        fatal_if(elapsed > tokenHoldBoundCycles(),
                 "TCC protected token service deadline miss at completion: "
                 "core=%u tx=%llu elapsed=%llu bound=%llu", m_version,
                 static_cast<unsigned long long>(m_transaction_serial),
                 static_cast<unsigned long long>(elapsed),
                 static_cast<unsigned long long>(tokenHoldBoundCycles()));
        ++m_tcc_protected_token_deadline_completions;
    } else {
        cancelProtectedServicePhase();
        ++m_tcc_protected_token_deadline_cancellations;
    }
    m_protected_token_deadline_armed = false;
    m_protected_token_deadline_start_tick = 0;
    ++m_protected_token_deadline_generation;
}

void
TCCSequencer::armProtectedServicePhase(
    ProtectedServicePhase phase, uint64_t bound)
{
    if (!m_protected_token_deadline_armed)
        return;
    fatal_if(phase == ProtectedServicePhase::None ||
                 m_protected_service_phase != ProtectedServicePhase::None ||
                 !m_token_hold_active || !m_commit_token_acquired ||
                 !m_ruby_system->tccCommitOwnedBy(m_version),
             "TCC context %u armed an invalid protected service phase",
             m_version);
    fatal_if(m_protected_service_phase_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted protected phase generations",
             m_version);
    m_protected_service_phase = phase;
    m_protected_service_phase_start_tick = curTick();
    m_protected_service_phase_bound_cycles = bound;
    const uint64_t generation = ++m_protected_service_phase_generation;
    const uint64_t serial = m_transaction_serial;
    const Tick start = curTick();
    ++m_tcc_protected_service_phase_deadline_arms;
    const uint64_t delay = checkedBoundAdd(
        bound, 1, "protected service phase deadline edge");
    schedule(new EventFunctionWrapper(
        [this, phase, generation, serial, start, bound] {
            if (m_protected_service_phase != phase ||
                generation != m_protected_service_phase_generation) {
                ++m_tcc_protected_service_phase_deadline_stale_events;
                return;
            }
            fatal_if(!m_protected_token_deadline_armed ||
                         !m_token_hold_active || !m_commit_token_acquired ||
                         !m_ruby_system->tccCommitOwnedBy(m_version) ||
                         m_transaction_serial != serial ||
                         m_protected_service_phase_start_tick != start,
                     "TCC context %u protected %s deadline lost its "
                     "transaction or owner", m_version,
                     protectedServicePhaseName(phase));
            const uint64_t elapsed = static_cast<uint64_t>(
                ticksToCycles(curTick() - start));
            fatal_if(elapsed <= bound,
                     "TCC context %u protected %s deadline fired early",
                     m_version, protectedServicePhaseName(phase));
            fatal("TCC protected service phase deadline miss: core=%u "
                  "tx=%llu phase=%s elapsed=%llu bound=%llu "
                  "data_acks=%llu install_acks=%llu publish_acks=%llu "
                  "release_acks=%llu", m_version,
                  static_cast<unsigned long long>(serial),
                  protectedServicePhaseName(phase),
                  static_cast<unsigned long long>(elapsed),
                  static_cast<unsigned long long>(bound),
                  static_cast<unsigned long long>(m_commit_data_acks_pending),
                  static_cast<unsigned long long>(
                      m_commit_install_acks_pending),
                  static_cast<unsigned long long>(
                      m_commit_publish_acks_pending),
                  static_cast<unsigned long long>(
                      m_commit_release_acks_pending));
        }, "TCC protected service phase deadline"),
        clockEdge(Cycles(delay)));
}

void
TCCSequencer::retireProtectedServicePhase(ProtectedServicePhase phase)
{
    if (!m_protected_token_deadline_armed)
        return;
    fatal_if(m_protected_service_phase != phase ||
                 !m_ruby_system->tccCommitOwnedBy(m_version),
             "TCC context %u retired an invalid protected %s phase",
             m_version, protectedServicePhaseName(phase));
    const uint64_t elapsed = static_cast<uint64_t>(ticksToCycles(
        curTick() - m_protected_service_phase_start_tick));
    fatal_if(elapsed > m_protected_service_phase_bound_cycles,
             "TCC protected service phase deadline miss at completion: "
             "core=%u tx=%llu phase=%s elapsed=%llu bound=%llu", m_version,
             static_cast<unsigned long long>(m_transaction_serial),
             protectedServicePhaseName(phase),
             static_cast<unsigned long long>(elapsed),
             static_cast<unsigned long long>(
                 m_protected_service_phase_bound_cycles));
    m_protected_service_phase = ProtectedServicePhase::None;
    m_protected_service_phase_start_tick = 0;
    m_protected_service_phase_bound_cycles = 0;
    ++m_protected_service_phase_generation;
    ++m_tcc_protected_service_phase_deadline_completions;
}

void
TCCSequencer::cancelProtectedServicePhase()
{
    if (m_protected_service_phase == ProtectedServicePhase::None)
        return;
    m_protected_service_phase = ProtectedServicePhase::None;
    m_protected_service_phase_start_tick = 0;
    m_protected_service_phase_bound_cycles = 0;
    ++m_protected_service_phase_generation;
    ++m_tcc_protected_service_phase_deadline_cancellations;
}

uint64_t
TCCSequencer::logicalAttemptBoundCycles() const
{
    if (!m_compose_logical_attempt_bound)
        return m_bound_logical_attempt_cycles;

    uint64_t bound = checkedBoundAdd(
        m_bound_logical_execution_cycles,
        m_bound_logical_terminal_pretoken_cycles,
        "ordinary execution + pre-token terminal bounds");
    return checkedBoundAdd(
        bound, tokenHoldBoundCycles(),
        "ordinary execution/pre-token + protected post-token bounds");
}

void
TCCSequencer::refreshLogicalResponseBounds()
{
    if (!m_logical_response_bound_check)
        return;

    const uint64_t attempt = logicalAttemptBoundCycles();
    m_tcc_configured_logical_attempt_bound_cycles = attempt;
    m_tcc_configured_logical_retry_gap_bound_cycles =
        m_bound_logical_retry_gap_cycles;
    if (m_compose_logical_attempt_bound) {
        m_tcc_configured_logical_terminal_posttoken_bound_cycles =
            tokenHoldBoundCycles();
        ++m_tcc_logical_attempt_bound_compositions;
    }
    const uint64_t attempt_gap = checkedBoundAdd(
        attempt, m_bound_logical_retry_gap_cycles,
        "logical ordinary-attempt + retry-gap bounds");
    const uint64_t retries = checkedBoundMultiply(
        m_bound_retry_aborts, attempt_gap,
        "logical retry count * attempt/gap bounds");
    m_tcc_configured_logical_response_bound_cycles = checkedBoundAdd(
        retries,
        static_cast<uint64_t>(
            m_tcc_configured_recovery_total_bound_cycles.value()),
        "logical retries + final recovery bound");
    if (m_compose_logical_attempt_bound) {
        DPRINTF(RubySequencer,
                "TCC_ATTEMPT_BOUND core=%u execution=%u pretoken=%u "
                "posttoken=%llu attempt=%llu gap=%u response=%llu\n",
                m_version, m_bound_logical_execution_cycles,
                m_bound_logical_terminal_pretoken_cycles,
                static_cast<unsigned long long>(tokenHoldBoundCycles()),
                static_cast<unsigned long long>(attempt),
                m_bound_logical_retry_gap_cycles,
                static_cast<unsigned long long>(
                    m_tcc_configured_logical_response_bound_cycles.value()));
    }
}

uint64_t
TCCSequencer::fifoWclBoundCycles() const
{
    const uint64_t cores = m_ruby_system->tccSequencerCount();
    fatal_if(!cores, "TCC FIFO WCL bound requires a registered sequencer");
    const uint64_t hold = tokenHoldBoundCycles();
    const uint64_t service = checkedBoundAdd(
        hold, m_bound_release_to_grant_cycles, "H_bound + P_bound");
    const uint64_t requests_ahead = checkedBoundMultiply(
        cores - 1, service, "FIFO requests ahead");
    uint64_t bound = checkedBoundAdd(1, requests_ahead,
                                     "commit-attempt admission cycle");
    return checkedBoundAdd(bound, hold, "target token hold");
}

uint64_t
TCCSequencer::fifoEndToEndBoundCycles() const
{
    const uint64_t cores = m_ruby_system->tccSequencerCount();
    fatal_if(!cores,
             "TCC FIFO end-to-end bound requires a registered sequencer");
    const uint64_t hold = tokenHoldBoundCycles();
    const uint64_t service = checkedBoundAdd(
        hold, m_bound_release_to_grant_cycles, "H_bound + G_bound");
    const uint64_t requests_ahead = checkedBoundMultiply(
        cores - 1, service, "FIFO requests ahead");
    uint64_t bound = checkedBoundAdd(
        requests_ahead, m_bound_idle_head_to_grant_cycles,
        "idle-head admission-to-grant bound");
    return checkedBoundAdd(bound, hold, "target token hold");
}

void
TCCSequencer::finishTokenHold(bool committed)
{
    if (!m_token_hold_active)
        return;
    retireProtectedTokenDeadline(committed);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_token_hold_start_tick));
    m_tcc_token_hold_cycles += cycles;
    if (cycles > m_tcc_max_token_hold_cycles.value())
        m_tcc_max_token_hold_cycles = cycles;
    ++m_tcc_token_hold_transactions;
    m_tcc_token_hold_cycle_distribution.sample(cycles);
    if (m_token_hold_bound_check && committed) {
        if (m_retry_bound_recovery_token_acquired) {
            ++m_tcc_token_hold_bound_retry_recovery_exclusions;
        } else if (m_overflow_serialized) {
            ++m_tcc_token_hold_bound_overflow_exclusions;
        } else {
            const TokenHoldBudget budget = tokenHoldBudget();
            m_tcc_configured_token_hold_bound_cycles = budget.total;
            m_tcc_configured_packet_bound_cycles = budget.packet;
            m_tcc_configured_collect_bound_cycles = budget.collect;
            m_tcc_configured_install_bound_cycles = budget.install;
            m_tcc_configured_l1_publish_bound_cycles = budget.l1Publish;
            m_tcc_configured_publish_bound_cycles = budget.publish;
            m_tcc_configured_release_bound_cycles = budget.release;
            m_tcc_configured_control_bound_cycles = budget.control;
            ++m_tcc_token_hold_bound_checks;
            if (cycles > m_tcc_max_checked_token_hold_cycles.value())
                m_tcc_max_checked_token_hold_cycles = cycles;
            if (cycles > budget.total) {
                ++m_tcc_token_hold_bound_violations;
                warn("TCC context %u transaction %llu token hold %llu "
                     "cycles exceeds configured H_bound %llu cycles",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(cycles),
                     static_cast<unsigned long long>(budget.total));
            }

            uint64_t accounted = checkedBoundAdd(
                m_current_packet_wait_cycles,
                m_current_collect_wait_cycles,
                "observed packet and collect phases");
            accounted = checkedBoundAdd(
                accounted, m_current_publish_wait_cycles,
                "observed publish phase");
            accounted = checkedBoundAdd(
                accounted, m_current_release_wait_cycles,
                "observed release phase");
            fatal_if(accounted > cycles,
                     "TCC context %u transaction %llu phase sum %llu "
                     "exceeds token hold %llu cycles",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(accounted),
                     static_cast<unsigned long long>(cycles));
            const uint64_t control = cycles - accounted;
            fatal_if(m_commit_control_gap != CommitControlGap::None,
                     "TCC context %u transaction %llu completed with an "
                     "active commit control gap",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial));
            fatal_if(m_current_control_gap_cycles > control,
                     "TCC context %u transaction %llu attributed control "
                     "%llu exceeds residual control %llu cycles",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(
                         m_current_control_gap_cycles),
                     static_cast<unsigned long long>(control));
            const uint64_t unattributed =
                control - m_current_control_gap_cycles;
            ++m_tcc_control_accounting_checks;
            m_tcc_checked_control_attributed_cycles +=
                m_current_control_gap_cycles;
            m_tcc_checked_control_unattributed_cycles += unattributed;
            if (m_current_control_gap_cycles >
                m_tcc_max_checked_control_attributed_cycles.value()) {
                m_tcc_max_checked_control_attributed_cycles =
                    m_current_control_gap_cycles;
            }
            if (unattributed >
                m_tcc_max_checked_control_unattributed_cycles.value()) {
                m_tcc_max_checked_control_unattributed_cycles =
                    unattributed;
            }
            DPRINTF(RubySequencer,
                    "TCC_CONTROL core=%u tx=%llu hold=%llu packet=%llu "
                    "collect=%llu publish=%llu release=%llu control=%llu "
                    "attributed=%llu unattributed=%llu source_waits=%llu "
                    "lines=%llu\n",
                    m_version,
                    static_cast<unsigned long long>(m_transaction_serial),
                    static_cast<unsigned long long>(cycles),
                    static_cast<unsigned long long>(
                        m_current_packet_wait_cycles),
                    static_cast<unsigned long long>(
                        m_current_collect_wait_cycles),
                    static_cast<unsigned long long>(
                        m_current_publish_wait_cycles),
                    static_cast<unsigned long long>(
                        m_current_release_wait_cycles),
                    static_cast<unsigned long long>(control),
                    static_cast<unsigned long long>(
                        m_current_control_gap_cycles),
                    static_cast<unsigned long long>(unattributed),
                    static_cast<unsigned long long>(
                        m_current_data_source_waits),
                    static_cast<unsigned long long>(m_write_lines.size()));

            auto check_phase = [this](const char *name, uint64_t actual,
                                      uint64_t bound,
                                      statistics::Scalar &maximum) {
                ++m_tcc_token_hold_phase_bound_checks;
                if (actual > maximum.value())
                    maximum = actual;
                if (actual > bound) {
                    ++m_tcc_token_hold_phase_bound_violations;
                    warn("TCC context %u transaction %llu %s phase %llu "
                         "cycles exceeds configured bound %llu cycles",
                         m_version,
                         static_cast<unsigned long long>(
                             m_transaction_serial),
                         name,
                         static_cast<unsigned long long>(actual),
                         static_cast<unsigned long long>(bound));
                }
            };
            check_phase("packet", m_current_packet_wait_cycles,
                        budget.packet, m_tcc_max_checked_packet_cycles);
            check_phase("collect", m_current_collect_wait_cycles,
                        budget.collect, m_tcc_max_checked_collect_cycles);
            check_phase("install", m_current_install_wait_cycles,
                        budget.install, m_tcc_max_checked_install_cycles);
            check_phase("l1-publish", m_current_l1_publish_wait_cycles,
                        budget.l1Publish,
                        m_tcc_max_checked_l1_publish_cycles);
            check_phase("publish", m_current_publish_wait_cycles,
                        budget.publish, m_tcc_max_checked_publish_cycles);
            check_phase("release", m_current_release_wait_cycles,
                        budget.release, m_tcc_max_checked_release_cycles);
            check_phase("control", control, budget.control,
                        m_tcc_max_checked_control_cycles);
        }
    }
    DPRINTF(RubySequencer,
            "TCC_FIFO event=token_release core=%u tx=%llu hold_cycles=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(cycles));
    m_token_hold_active = false;
    m_token_hold_start_tick = 0;
}

void
TCCSequencer::finishPacketWait()
{
    if (!m_packet_wait_active)
        return;
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_packet_wait_start_tick));
    m_tcc_packet_wait_cycles += cycles;
    if (cycles > m_tcc_max_packet_wait_cycles.value())
        m_tcc_max_packet_wait_cycles = cycles;
    ++m_tcc_packet_wait_transactions;
    m_tcc_packet_wait_cycle_distribution.sample(cycles);
    m_current_packet_wait_cycles = cycles;
    m_packet_wait_active = false;
    m_packet_wait_start_tick = 0;
}

void
TCCSequencer::startCommitControlGap(CommitControlGap gap)
{
    fatal_if(gap == CommitControlGap::None,
             "TCC context %u cannot start an empty control gap", m_version);
    fatal_if(m_commit_control_gap != CommitControlGap::None,
             "TCC context %u started overlapping commit control gaps",
             m_version);
    m_commit_control_gap = gap;
    m_commit_control_gap_start_tick = curTick();
}

void
TCCSequencer::finishCommitControlGap(CommitControlGap expected)
{
    fatal_if(m_commit_control_gap == CommitControlGap::None,
             "TCC context %u finished a commit control gap that was never "
             "started", m_version);
    fatal_if(m_commit_control_gap != expected,
             "TCC context %u advanced the wrong commit control gap",
             m_version);

    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_control_gap_start_tick));
    m_current_control_gap_cycles = checkedBoundAdd(
        m_current_control_gap_cycles, cycles,
        "observed commit control gaps");

    auto record = [cycles](statistics::Scalar &total,
                           statistics::Scalar &transitions,
                           statistics::Scalar &maximum) {
        total += cycles;
        ++transitions;
        if (cycles > maximum.value())
            maximum = cycles;
    };
    switch (expected) {
      case CommitControlGap::DataSourceToCollect:
        record(m_tcc_control_data_source_to_collect_cycles,
               m_tcc_control_data_source_to_collect_transitions,
               m_tcc_control_max_data_source_to_collect_cycles);
        break;
      case CommitControlGap::CollectToPublish:
        record(m_tcc_control_collect_to_publish_cycles,
               m_tcc_control_collect_to_publish_transitions,
               m_tcc_control_max_collect_to_publish_cycles);
        break;
      case CommitControlGap::PublishToRelease:
        record(m_tcc_control_publish_to_release_cycles,
               m_tcc_control_publish_to_release_transitions,
               m_tcc_control_max_publish_to_release_cycles);
        break;
      case CommitControlGap::ReleaseToFinish:
        record(m_tcc_control_release_to_finish_cycles,
               m_tcc_control_release_to_finish_transitions,
               m_tcc_control_max_release_to_finish_cycles);
        break;
      case CommitControlGap::None:
        panic("TCC context %u finished an empty control gap", m_version);
    }

    m_commit_control_gap = CommitControlGap::None;
    m_commit_control_gap_start_tick = 0;
}

void
TCCSequencer::finishCommitDataPrepareWait()
{
    if (!m_commit_data_prepare_wait_active)
        return;
    const uint64_t cycles = static_cast<uint64_t>(ticksToCycles(
        curTick() - m_commit_data_prepare_wait_start_tick));
    m_tcc_commit_data_prepare_wait_cycles += cycles;
    if (cycles > m_tcc_max_commit_data_prepare_wait_cycles.value())
        m_tcc_max_commit_data_prepare_wait_cycles = cycles;
    ++m_tcc_commit_data_prepare_wait_transactions;
    m_commit_data_prepare_wait_active = false;
    m_commit_data_prepare_wait_start_tick = 0;
}

void
TCCSequencer::scheduleCommitDataSourceRetry()
{
    if (!m_commit_data_prepare_wait_active) {
        m_commit_data_prepare_wait_active = true;
        m_commit_data_prepare_wait_start_tick = curTick();
    }
    if (m_commit_data_source_retry_scheduled) {
        if (m_commit_token_acquired &&
            m_commit_control_gap == CommitControlGap::None) {
            startCommitControlGap(CommitControlGap::DataSourceToCollect);
        }
        return;
    }

    m_commit_data_source_retry_scheduled = true;
    m_commit_data_source_retry_serial = m_transaction_serial;
    if (m_commit_token_acquired)
        startCommitControlGap(CommitControlGap::DataSourceToCollect);
    const uint64_t serial = m_transaction_serial;
    schedule(new EventFunctionWrapper(
        [this, serial] {
            if (!m_commit_data_source_retry_scheduled ||
                m_commit_data_source_retry_serial != serial) {
                return;
            }
            m_commit_data_source_retry_scheduled = false;
            m_commit_data_source_retry_serial = 0;
            if (m_tm_active && m_commit_waiting &&
                !m_commit_data_prepared && !m_commit_data_sent &&
                m_transaction_serial == serial) {
                tccNotifyCommitReady();
            }
        }, "TCC commit data-source retry"),
        clockEdge(Cycles(1)));
}

void
TCCSequencer::recordRetryPriorityBlocker(int64_t blocker)
{
    fatal_if(blocker < 0, "Invalid TCC retry-priority blocker");
    auto *sequencer = m_ruby_system->getTCCSequencer(
        static_cast<uint32_t>(blocker));
    const uint64_t blocker_tx = sequencer ? sequencer->tmTransactionSerial() : 0;
    if (m_retry_priority_blocker_context >= 0 &&
        (m_retry_priority_blocker_context != blocker ||
         m_retry_priority_blocker_transaction != blocker_tx)) {
        ++m_tcc_retry_priority_blocker_switches;
    }
    if (m_retry_priority_blocker_context != blocker ||
        m_retry_priority_blocker_transaction != blocker_tx) {
        DPRINTF(RubySequencer,
                "TCC_BLOCKER waiter_core=%u waiter_tx=%llu stage=retry "
                "blocker_core=%lld blocker_tx=%llu\n",
                m_version,
                static_cast<unsigned long long>(m_transaction_serial),
                static_cast<long long>(blocker),
                static_cast<unsigned long long>(blocker_tx));
    }
    m_retry_priority_blocker_context = blocker;
    m_retry_priority_blocker_transaction = blocker_tx;
}

uint64_t
TCCSequencer::currentInstructionCount() const
{
    fatal_if(m_version >= system->threads.size() ||
             !system->threads[m_version],
             "TCC sequencer %u has no matching CPU thread context", m_version);
    return system->threads[m_version]->getCurrentInstCount();
}

void
TCCSequencer::recordConflictProgress()
{
    if (m_conflict_recorded_this_transaction)
        return;
    m_conflict_recorded_this_transaction = true;

    const Tick now = curTick();
    const uint64_t instruction = currentInstructionCount();
    if (m_conflict_progress_pending) {
        ++m_tcc_conflict_progress_repeated_aborts;
        return;
    }

    m_conflict_progress_pending = true;
    m_first_conflict_tick = now;
    m_first_conflict_instruction = instruction;
    m_first_conflict_age_cycles = static_cast<uint64_t>(
        ticksToCycles(now - m_begin_tick));
    m_first_conflict_age_instructions = instruction - m_begin_instruction;
    m_tcc_first_conflict_age_cycles.sample(m_first_conflict_age_cycles);
    m_tcc_first_conflict_age_instructions.sample(
        m_first_conflict_age_instructions);
}

void
TCCSequencer::recordCommitProgress()
{
    const Tick now = curTick();
    const uint64_t instruction = currentInstructionCount();
    const uint64_t transaction_cycles = static_cast<uint64_t>(
        ticksToCycles(now - m_begin_tick));
    const uint64_t transaction_instructions =
        instruction - m_begin_instruction;

    m_tcc_committed_transaction_cycles.sample(transaction_cycles);
    m_tcc_committed_transaction_instructions.sample(
        transaction_instructions);
    if (!m_conflict_progress_pending)
        return;

    m_tcc_conflict_recovery_cycles.sample(static_cast<uint64_t>(
        ticksToCycles(now - m_first_conflict_tick)));
    m_tcc_conflict_recovery_instructions.sample(
        instruction - m_first_conflict_instruction);
    m_tcc_conflict_final_retry_cycles.sample(transaction_cycles);
    m_tcc_conflict_final_retry_instructions.sample(
        transaction_instructions);
    const bool cycle_clamp = m_first_conflict_age_cycles > transaction_cycles;
    const bool instruction_clamp =
        m_first_conflict_age_instructions > transaction_instructions;
    if (cycle_clamp || instruction_clamp)
        ++m_tcc_conflict_progress_proxy_clamps;
    m_tcc_conflict_estimated_remaining_cycles.sample(
        cycle_clamp ? 0 : transaction_cycles - m_first_conflict_age_cycles);
    m_tcc_conflict_estimated_remaining_instructions.sample(
        instruction_clamp ? 0 : transaction_instructions -
            m_first_conflict_age_instructions);
    const uint64_t progress_percent = transaction_instructions == 0 ? 100 :
        std::min<uint64_t>(100, 100 * m_first_conflict_age_instructions /
            transaction_instructions);
    m_tcc_conflict_estimated_progress_percent.sample(progress_percent);
    ++m_tcc_conflict_progress_recovered_samples;
    m_conflict_progress_pending = false;
}

void
TCCSequencer::recordRestartableAbort(bool conflict, bool deadline)
{
    fatal_if(conflict == deadline,
             "TCC context %u retry accounting requires exactly one "
             "restartable abort cause", m_version);
    fatal_if(m_logical_retry_aborts == std::numeric_limits<uint64_t>::max(),
             "TCC context %u logical retry-abort counter overflowed",
             m_version);

    ++m_logical_retry_aborts;
    if (conflict)
        ++m_logical_retry_conflict_aborts;
    else
        ++m_logical_retry_deadline_aborts;

    fatal_if(m_logical_retry_aborts !=
                 m_logical_retry_conflict_aborts +
                     m_logical_retry_deadline_aborts,
             "TCC context %u logical retry-abort accounting diverged",
             m_version);
    if (m_logical_retry_aborts >
            m_tcc_max_retry_aborts_in_episode.value()) {
        m_tcc_max_retry_aborts_in_episode = m_logical_retry_aborts;
    }

    if (!m_retry_abort_bound_check)
        return;

    ++m_tcc_retry_abort_bound_checks;
    if (conflict)
        ++m_tcc_retry_abort_conflict_checks;
    else
        ++m_tcc_retry_abort_deadline_checks;

    if (m_logical_retry_aborts > m_bound_retry_aborts &&
        !m_retry_abort_bound_violation_recorded) {
        ++m_tcc_retry_abort_bound_violations;
        m_retry_abort_bound_violation_recorded = true;
        warn("TCC context %u logical transaction exceeded the configured "
             "retry-abort bound: observed %llu, bound %u",
             m_version,
             static_cast<unsigned long long>(m_logical_retry_aborts),
             m_bound_retry_aborts);
    }
}

void
TCCSequencer::finishRetryEpisode(bool committed)
{
    fatal_if(m_logical_retry_aborts !=
                 m_logical_retry_conflict_aborts +
                     m_logical_retry_deadline_aborts,
             "TCC context %u logical retry-abort accounting diverged at "
             "episode completion", m_version);
    fatal_if(m_retry_abort_bound_violation_recorded &&
                 (!m_retry_abort_bound_check ||
                  m_logical_retry_aborts <= m_bound_retry_aborts),
             "TCC context %u retained an invalid retry-bound violation",
             m_version);

    if (m_logical_retry_aborts) {
        if (committed)
            ++m_tcc_commits_after_retry;
        else
            ++m_tcc_retry_episodes_censored;
    }
    m_logical_retry_aborts = 0;
    m_logical_retry_conflict_aborts = 0;
    m_logical_retry_deadline_aborts = 0;
    m_retry_abort_bound_violation_recorded = false;
}

void
TCCSequencer::armLogicalExecutionDeadline()
{
    if (!m_enforce_logical_execution_deadline)
        return;
    if (m_retry_bound_recovery_active) {
        ++m_tcc_logical_execution_deadline_recovery_exclusions;
        return;
    }

    fatal_if(m_logical_execution_deadline_armed || !m_tm_active ||
                 !m_execution_phase_active || m_commit_waiting ||
                 m_begin_tick != curTick(),
             "TCC context %u armed an invalid logical execution deadline",
             m_version);
    fatal_if(m_logical_execution_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical execution deadline "
             "generations", m_version);

    ++m_logical_execution_deadline_generation;
    m_logical_execution_deadline_armed = true;
    m_logical_execution_deadline_start_tick = m_begin_tick;
    const uint64_t generation = m_logical_execution_deadline_generation;
    const uint64_t serial = m_transaction_serial;
    const Tick start_tick = m_begin_tick;
    ++m_tcc_logical_execution_deadline_arms;

    const uint64_t delay = checkedBoundAdd(
        static_cast<uint64_t>(m_bound_logical_execution_cycles), 1,
        "logical execution deadline edge");
    schedule(new EventFunctionWrapper(
        [this, generation, serial, start_tick] {
            if (!m_logical_execution_deadline_armed ||
                generation != m_logical_execution_deadline_generation) {
                ++m_tcc_logical_execution_deadline_stale_events;
                return;
            }
            fatal_if(!m_tm_active || !m_execution_phase_active ||
                         m_commit_waiting ||
                         serial != m_transaction_serial ||
                         start_tick != m_begin_tick ||
                         start_tick !=
                             m_logical_execution_deadline_start_tick,
                     "TCC context %u retained a live execution deadline "
                     "for a different transaction or phase", m_version);
            fatal_if(!expireLogicalExecutionDeadline(true),
                     "TCC context %u logical execution deadline event fired "
                     "before the configured bound elapsed", m_version);
            tmAbort(false, false, false, true);
            pseudo_inst::scheduleTmConflictRestart(m_version, false);
        }, "TCC logical execution deadline"),
        clockEdge(Cycles(delay)));
}

void
TCCSequencer::retireLogicalExecutionDeadline(bool terminal_request)
{
    if (!m_logical_execution_deadline_armed)
        return;

    fatal_if(!m_enforce_logical_execution_deadline || !m_tm_active ||
                 !m_execution_phase_active ||
                 m_logical_execution_deadline_start_tick != m_begin_tick ||
                 curTick() < m_begin_tick,
             "TCC context %u retired an invalid logical execution deadline",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_begin_tick));
    fatal_if(cycles > m_bound_logical_execution_cycles,
             "TCC context %u retired an expired logical execution deadline",
             m_version);
    fatal_if(m_logical_execution_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical execution deadline "
             "generations", m_version);

    m_logical_execution_deadline_armed = false;
    m_logical_execution_deadline_start_tick = 0;
    ++m_logical_execution_deadline_generation;
    if (terminal_request)
        ++m_tcc_logical_execution_deadline_met_commits;
    else
        ++m_tcc_logical_execution_deadline_cancellations;
}

bool
TCCSequencer::expireLogicalExecutionDeadline(bool asynchronous)
{
    if (!m_logical_execution_deadline_armed)
        return false;

    fatal_if(!m_enforce_logical_execution_deadline || !m_tm_active ||
                 !m_execution_phase_active || m_commit_waiting ||
                 m_logical_execution_deadline_start_tick != m_begin_tick ||
                 curTick() < m_begin_tick,
             "TCC context %u checked an invalid logical execution deadline",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_begin_tick));
    if (cycles <= m_bound_logical_execution_cycles)
        return false;
    fatal_if(m_logical_execution_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical execution deadline "
             "generations", m_version);

    m_logical_execution_deadline_armed = false;
    m_logical_execution_deadline_start_tick = 0;
    ++m_logical_execution_deadline_generation;
    ++m_tcc_logical_execution_deadline_aborts;
    if (asynchronous)
        ++m_tcc_logical_execution_deadline_event_aborts;
    else
        ++m_tcc_logical_execution_deadline_synchronous_aborts;
    if (cycles >
        m_tcc_max_logical_execution_deadline_abort_cycles.value()) {
        m_tcc_max_logical_execution_deadline_abort_cycles = cycles;
    }
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"EXECUTION_DEADLINE_ABORT\","
            "\"core\":%u,\"tx\":%llu,\"elapsed\":%llu,\"bound\":%u,"
            "\"source\":\"%s\"}\n", m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(cycles),
            m_bound_logical_execution_cycles,
            asynchronous ? "event" : "terminal");
    return true;
}

void
TCCSequencer::armLogicalTerminalPretokenDeadline()
{
    if (!m_enforce_logical_terminal_pretoken_deadline)
        return;
    if (m_retry_bound_recovery_active) {
        ++m_tcc_logical_terminal_pretoken_deadline_recovery_exclusions;
        return;
    }
    if (m_commit_token_acquired) {
        ++m_tcc_logical_terminal_pretoken_deadline_preacquired_exclusions;
        return;
    }

    fatal_if(m_logical_terminal_pretoken_deadline_armed || !m_tm_active ||
                 !m_commit_waiting || m_execution_phase_active ||
                 m_commit_data_sent || m_commit_attempt_tick != curTick(),
             "TCC context %u armed an invalid logical pre-token terminal "
             "deadline", m_version);
    fatal_if(m_logical_terminal_pretoken_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical pre-token terminal deadline "
             "generations", m_version);

    ++m_logical_terminal_pretoken_deadline_generation;
    m_logical_terminal_pretoken_deadline_armed = true;
    m_logical_terminal_pretoken_deadline_start_tick = m_commit_attempt_tick;
    const uint64_t generation =
        m_logical_terminal_pretoken_deadline_generation;
    const uint64_t serial = m_transaction_serial;
    const Tick start_tick = m_commit_attempt_tick;
    ++m_tcc_logical_terminal_pretoken_deadline_arms;

    const uint64_t delay = checkedBoundAdd(
        static_cast<uint64_t>(m_bound_logical_terminal_pretoken_cycles), 1,
        "logical pre-token terminal deadline edge");
    schedule(new EventFunctionWrapper(
        [this, generation, serial, start_tick] {
            if (!m_logical_terminal_pretoken_deadline_armed ||
                generation !=
                    m_logical_terminal_pretoken_deadline_generation) {
                ++m_tcc_logical_terminal_pretoken_deadline_stale_events;
                return;
            }
            fatal_if(!m_tm_active || !m_commit_waiting ||
                         m_commit_token_acquired || m_commit_data_sent ||
                         serial != m_transaction_serial ||
                         start_tick != m_commit_attempt_tick ||
                         start_tick !=
                             m_logical_terminal_pretoken_deadline_start_tick,
                     "TCC context %u retained a live pre-token terminal "
                     "deadline for a different transaction or phase",
                     m_version);
            fatal_if(!expireLogicalTerminalPretokenDeadline(true),
                     "TCC context %u logical pre-token terminal deadline "
                     "event fired before the configured bound elapsed",
                     m_version);
            tmAbort(false, false, false, true);
            pseudo_inst::scheduleTmConflictRestart(m_version, false);
        }, "TCC logical pre-token terminal deadline"),
        clockEdge(Cycles(delay)));
}

void
TCCSequencer::retireLogicalTerminalPretokenDeadline(bool token_acquired)
{
    if (!m_logical_terminal_pretoken_deadline_armed)
        return;

    fatal_if(!m_enforce_logical_terminal_pretoken_deadline || !m_tm_active ||
                 !m_commit_waiting || m_commit_data_sent ||
                 m_logical_terminal_pretoken_deadline_start_tick !=
                     m_commit_attempt_tick ||
                 curTick() < m_commit_attempt_tick ||
                 (token_acquired && !m_commit_token_acquired),
             "TCC context %u retired an invalid logical pre-token terminal "
             "deadline", m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_attempt_tick));
    fatal_if(cycles > m_bound_logical_terminal_pretoken_cycles,
             "TCC context %u retired an expired logical pre-token terminal "
             "deadline", m_version);
    fatal_if(m_logical_terminal_pretoken_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical pre-token terminal deadline "
             "generations", m_version);

    m_logical_terminal_pretoken_deadline_armed = false;
    m_logical_terminal_pretoken_deadline_start_tick = 0;
    ++m_logical_terminal_pretoken_deadline_generation;
    if (token_acquired)
        ++m_tcc_logical_terminal_pretoken_deadline_met_grants;
    else
        ++m_tcc_logical_terminal_pretoken_deadline_cancellations;
}

bool
TCCSequencer::expireLogicalTerminalPretokenDeadline(bool asynchronous)
{
    if (!m_logical_terminal_pretoken_deadline_armed)
        return false;

    fatal_if(!m_enforce_logical_terminal_pretoken_deadline || !m_tm_active ||
                 !m_commit_waiting || m_commit_token_acquired ||
                 m_commit_data_sent ||
                 m_logical_terminal_pretoken_deadline_start_tick !=
                     m_commit_attempt_tick ||
                 curTick() < m_commit_attempt_tick,
             "TCC context %u checked an invalid logical pre-token terminal "
             "deadline", m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_attempt_tick));
    if (cycles <= m_bound_logical_terminal_pretoken_cycles)
        return false;
    fatal_if(m_logical_terminal_pretoken_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical pre-token terminal deadline "
             "generations", m_version);

    m_logical_terminal_pretoken_deadline_armed = false;
    m_logical_terminal_pretoken_deadline_start_tick = 0;
    ++m_logical_terminal_pretoken_deadline_generation;
    ++m_tcc_logical_terminal_pretoken_deadline_aborts;
    if (asynchronous)
        ++m_tcc_logical_terminal_pretoken_deadline_event_aborts;
    else
        ++m_tcc_logical_terminal_pretoken_deadline_synchronous_aborts;
    if (cycles >
        m_tcc_max_logical_terminal_pretoken_deadline_abort_cycles.value()) {
        m_tcc_max_logical_terminal_pretoken_deadline_abort_cycles = cycles;
    }
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"TERMINAL_PRETOKEN_DEADLINE_ABORT\","
            "\"core\":%u,\"tx\":%llu,\"elapsed\":%llu,\"bound\":%u,"
            "\"source\":\"%s\"}\n", m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(cycles),
            m_bound_logical_terminal_pretoken_cycles,
            asynchronous ? "event" : "terminal");
    return true;
}

void
TCCSequencer::startLogicalResponseAttempt()
{
    if (!m_logical_response_bound_check)
        return;
    refreshLogicalResponseBounds();

    const Tick now = curTick();
    fatal_if(m_begin_tick != now,
             "TCC context %u logical attempt did not start at TSTART",
             m_version);
    if (!m_logical_response_active) {
        fatal_if(m_logical_retry_aborts || m_logical_response_gap_pending,
                 "TCC context %u started a logical timing episode with "
                 "stale retry state", m_version);
        m_logical_response_active = true;
        m_logical_response_start_tick = now;
        return;
    }

    fatal_if(!m_logical_response_gap_pending ||
                 now < m_logical_response_last_abort_tick ||
                 !m_logical_retry_gap_schedule_seen ||
                 !m_logical_retry_gap_event_seen ||
                 !m_logical_retry_gap_ready_seen ||
                 m_logical_retry_gap_schedule_tick <
                     m_logical_response_last_abort_tick ||
                 m_logical_retry_gap_event_tick <
                     m_logical_retry_gap_schedule_tick ||
                 m_logical_retry_gap_ready_tick <
                     m_logical_retry_gap_event_tick ||
                 now < m_logical_retry_gap_ready_tick,
             "TCC context %u restarted a logical timing episode without "
             "a valid phased abort-to-restart gap", m_version);
    retireLogicalRetryGapDeadline();
    const Tick gap = now - m_logical_response_last_abort_tick;
    const Tick dispatch = m_logical_retry_gap_schedule_tick -
        m_logical_response_last_abort_tick;
    const Tick scheduled = m_logical_retry_gap_event_tick -
        m_logical_retry_gap_schedule_tick;
    const Tick suspend = m_logical_retry_gap_ready_tick -
        m_logical_retry_gap_event_tick;
    const Tick sequencer_wait = now - m_logical_retry_gap_ready_tick;
    const Tick phased = dispatch + scheduled + suspend + sequencer_wait;
    ++m_tcc_logical_retry_gap_phase_accounting_checks;
    if (phased != gap) {
        ++m_tcc_logical_retry_gap_phase_accounting_violations;
        fatal("TCC context %u retry-gap phase accounting mismatch: "
              "dispatch=%llu scheduled=%llu suspend=%llu sequencer=%llu "
              "total=%llu", m_version,
              static_cast<unsigned long long>(dispatch),
              static_cast<unsigned long long>(scheduled),
              static_cast<unsigned long long>(suspend),
              static_cast<unsigned long long>(sequencer_wait),
              static_cast<unsigned long long>(gap));
    }
    fatal_if(m_logical_retry_gap_suspend_wait_open,
             "TCC context %u restarted with an open CPU suspend sample",
             m_version);
    Tick classified_suspend = 0;
    for (Tick ticks : m_logical_retry_gap_suspend_wait_ticks)
        classified_suspend += ticks;
    ++m_tcc_retry_suspend_classification_checks;
    if (classified_suspend != suspend) {
        ++m_tcc_retry_suspend_classification_violations;
        fatal("TCC context %u safe-suspension classification mismatch: "
              "classified=%llu suspend=%llu", m_version,
              static_cast<unsigned long long>(classified_suspend),
              static_cast<unsigned long long>(suspend));
    }
    const uint64_t dispatch_cycles = static_cast<uint64_t>(
        ticksToCycles(dispatch));
    const uint64_t scheduled_cycles = static_cast<uint64_t>(
        ticksToCycles(scheduled));
    const uint64_t suspend_cycles = static_cast<uint64_t>(
        ticksToCycles(suspend));
    const uint64_t sequencer_wait_cycles = static_cast<uint64_t>(
        ticksToCycles(sequencer_wait));
    m_tcc_logical_retry_gap_dispatch_cycles += dispatch_cycles;
    m_tcc_logical_retry_gap_scheduled_cycles += scheduled_cycles;
    m_tcc_logical_retry_gap_suspend_cycles += suspend_cycles;
    m_tcc_logical_retry_gap_sequencer_wait_cycles += sequencer_wait_cycles;
    const uint64_t suspend_running_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[0]));
    const uint64_t suspend_fault_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[1]));
    const uint64_t suspend_translation_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[2]));
    const uint64_t suspend_icache_retry_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[3]));
    const uint64_t suspend_icache_response_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[4]));
    const uint64_t suspend_dcache_retry_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[5]));
    const uint64_t suspend_dcache_response_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[6]));
    const uint64_t suspend_idle_other_cycles = static_cast<uint64_t>(
        ticksToCycles(m_logical_retry_gap_suspend_wait_ticks[7]));
    const Tick ifetch_response_ticks =
        m_logical_retry_gap_suspend_wait_ticks[4];
    const Tick data_response_ticks =
        m_logical_retry_gap_suspend_wait_ticks[6];
    fatal_if(ifetch_response_ticks + data_response_ticks > suspend,
             "TCC context %u I/D response drain exceeds safe suspension",
             m_version);
    const Tick uncovered_drain_ticks =
        suspend - ifetch_response_ticks - data_response_ticks;
    m_tcc_retry_suspend_running_cycles += suspend_running_cycles;
    m_tcc_retry_suspend_fault_cycles += suspend_fault_cycles;
    m_tcc_retry_suspend_translation_cycles += suspend_translation_cycles;
    m_tcc_retry_suspend_icache_retry_cycles += suspend_icache_retry_cycles;
    m_tcc_retry_suspend_icache_response_cycles +=
        suspend_icache_response_cycles;
    m_tcc_retry_suspend_dcache_retry_cycles += suspend_dcache_retry_cycles;
    m_tcc_retry_suspend_dcache_response_cycles +=
        suspend_dcache_response_cycles;
    m_tcc_retry_suspend_idle_other_cycles += suspend_idle_other_cycles;
    if (suspend_icache_response_cycles >
        m_tcc_max_abort_ifetch_response_cycles.value()) {
        m_tcc_max_abort_ifetch_response_cycles =
            suspend_icache_response_cycles;
    }
    if (suspend_dcache_response_cycles >
        m_tcc_max_abort_data_response_cycles.value()) {
        m_tcc_max_abort_data_response_cycles =
            suspend_dcache_response_cycles;
    }
    if (m_abort_drain_bound_check) {
        if (ifetch_response_ticks) {
            ++m_tcc_abort_ifetch_response_bound_checks;
            if (suspend_icache_response_cycles >
                m_bound_ifetch_response_cycles) {
                ++m_tcc_abort_ifetch_response_bound_violations;
            }
        }
        if (data_response_ticks) {
            ++m_tcc_abort_data_response_bound_checks;
            if (suspend_dcache_response_cycles >
                m_bound_data_response_cycles) {
                ++m_tcc_abort_data_response_bound_violations;
            }
        }
        if (uncovered_drain_ticks) {
            ++m_tcc_abort_drain_uncovered_gaps;
            m_tcc_abort_drain_uncovered_cycles +=
                static_cast<uint64_t>(ticksToCycles(uncovered_drain_ticks));
        }
    }
    if (dispatch_cycles >
        m_tcc_max_logical_retry_gap_dispatch_cycles.value()) {
        m_tcc_max_logical_retry_gap_dispatch_cycles = dispatch_cycles;
    }
    if (scheduled_cycles >
        m_tcc_max_logical_retry_gap_scheduled_cycles.value()) {
        m_tcc_max_logical_retry_gap_scheduled_cycles = scheduled_cycles;
    }
    if (suspend_cycles >
        m_tcc_max_logical_retry_gap_suspend_cycles.value()) {
        m_tcc_max_logical_retry_gap_suspend_cycles = suspend_cycles;
    }
    if (sequencer_wait_cycles >
        m_tcc_max_logical_retry_gap_sequencer_wait_cycles.value()) {
        m_tcc_max_logical_retry_gap_sequencer_wait_cycles =
            sequencer_wait_cycles;
    }
    DPRINTF(RubySequencer,
            "TCC_RETRY_GAP_PHASES core=%u tx=%llu dispatch=%llu "
            "scheduled=%llu suspend=%llu sequencer=%llu total=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(dispatch_cycles),
            static_cast<unsigned long long>(scheduled_cycles),
            static_cast<unsigned long long>(suspend_cycles),
            static_cast<unsigned long long>(sequencer_wait_cycles),
            static_cast<unsigned long long>(ticksToCycles(gap)));
    DPRINTF(RubySequencer,
            "TCC_RETRY_SUSPEND_STATES core=%u tx=%llu running=%llu "
            "fault=%llu translation=%llu icache_retry=%llu "
            "icache_response=%llu dcache_retry=%llu "
            "dcache_response=%llu idle_other=%llu total=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(suspend_running_cycles),
            static_cast<unsigned long long>(suspend_fault_cycles),
            static_cast<unsigned long long>(suspend_translation_cycles),
            static_cast<unsigned long long>(suspend_icache_retry_cycles),
            static_cast<unsigned long long>(suspend_icache_response_cycles),
            static_cast<unsigned long long>(suspend_dcache_retry_cycles),
            static_cast<unsigned long long>(suspend_dcache_response_cycles),
            static_cast<unsigned long long>(suspend_idle_other_cycles),
            static_cast<unsigned long long>(suspend_cycles));
    m_logical_response_gap_ticks = checkedBoundAdd(
        m_logical_response_gap_ticks, gap,
        "logical accumulated retry-gap ticks");
    ++m_logical_response_gap_count;
    const uint64_t cycles = static_cast<uint64_t>(ticksToCycles(gap));
    m_tcc_logical_retry_gap_cycles += cycles;
    if (cycles > m_tcc_max_logical_retry_gap_cycles.value())
        m_tcc_max_logical_retry_gap_cycles = cycles;
    ++m_tcc_logical_retry_gap_bound_checks;
    if (cycles > m_bound_logical_retry_gap_cycles) {
        ++m_tcc_logical_retry_gap_bound_violations;
        warn("TCC context %u logical transaction retry gap %llu cycles "
             "exceeds configured bound %u cycles", m_version,
             static_cast<unsigned long long>(cycles),
             m_bound_logical_retry_gap_cycles);
    }
    m_logical_response_gap_pending = false;
    m_logical_response_last_abort_tick = 0;
    m_logical_retry_gap_schedule_seen = false;
    m_logical_retry_gap_event_seen = false;
    m_logical_retry_gap_ready_seen = false;
    m_logical_retry_gap_schedule_tick = 0;
    m_logical_retry_gap_event_tick = 0;
    m_logical_retry_gap_ready_tick = 0;
    m_logical_retry_gap_suspend_wait_ticks.fill(0);
    m_logical_retry_gap_suspend_wait_class = 0;
    m_logical_retry_gap_suspend_wait_start_tick = 0;
}

void
TCCSequencer::recordLogicalAttemptPhases(
    Tick total, bool committed, bool entered_commit, bool conflict,
    bool outstanding, bool deadline)
{
    if (!m_logical_response_bound_check || m_retry_bound_recovery_active)
        return;

    fatal_if(curTick() < m_begin_tick,
             "TCC context %u ordinary attempt ended before TSTART",
             m_version);
    Tick execution = total;
    Tick terminal = 0;
    Tick terminal_pretoken = 0;
    Tick terminal_posttoken = 0;
    if (entered_commit) {
        fatal_if(m_commit_attempt_tick < m_begin_tick ||
                     m_commit_attempt_tick > curTick(),
                 "TCC context %u ordinary attempt has an invalid first "
                 "TCOMMIT marker", m_version);
        execution = m_commit_attempt_tick - m_begin_tick;
        terminal = curTick() - m_commit_attempt_tick;
        if (!m_token_hold_active) {
            terminal_pretoken = terminal;
        } else {
            fatal_if(m_token_hold_start_tick > curTick(),
                     "TCC context %u ordinary attempt has a future token "
                     "grant marker", m_version);
            if (m_token_hold_start_tick <= m_commit_attempt_tick) {
                // Capacity-overflow serialization can acquire the token
                // before the architectural TCOMMIT boundary.
                terminal_posttoken = terminal;
            } else {
                terminal_pretoken =
                    m_token_hold_start_tick - m_commit_attempt_tick;
                terminal_posttoken = curTick() - m_token_hold_start_tick;
            }
        }
    }

    ++m_tcc_logical_attempt_phase_accounting_checks;
    if (execution + terminal != total) {
        ++m_tcc_logical_attempt_phase_accounting_violations;
        fatal("TCC context %u ordinary attempt phase accounting mismatch: "
              "execution=%llu terminal=%llu total=%llu", m_version,
              static_cast<unsigned long long>(execution),
              static_cast<unsigned long long>(terminal),
              static_cast<unsigned long long>(total));
    }
    ++m_tcc_logical_attempt_terminal_split_checks;
    if (terminal_pretoken + terminal_posttoken != terminal) {
        ++m_tcc_logical_attempt_terminal_split_violations;
        fatal("TCC context %u ordinary attempt terminal split mismatch: "
              "pretoken=%llu posttoken=%llu terminal=%llu", m_version,
              static_cast<unsigned long long>(terminal_pretoken),
              static_cast<unsigned long long>(terminal_posttoken),
              static_cast<unsigned long long>(terminal));
    }

    const uint64_t execution_cycles = static_cast<uint64_t>(
        ticksToCycles(execution));
    const uint64_t terminal_cycles = static_cast<uint64_t>(
        ticksToCycles(terminal));
    const uint64_t terminal_pretoken_cycles = static_cast<uint64_t>(
        ticksToCycles(terminal_pretoken));
    const uint64_t terminal_posttoken_cycles = static_cast<uint64_t>(
        ticksToCycles(terminal_posttoken));
    const uint64_t total_cycles = static_cast<uint64_t>(
        ticksToCycles(total));
    m_tcc_logical_attempt_execution_cycles += execution_cycles;
    m_tcc_logical_attempt_terminal_cycles += terminal_cycles;
    m_tcc_logical_attempt_terminal_pretoken_cycles +=
        terminal_pretoken_cycles;
    m_tcc_logical_attempt_terminal_posttoken_cycles +=
        terminal_posttoken_cycles;
    if (execution_cycles >
        m_tcc_max_logical_attempt_execution_cycles.value()) {
        m_tcc_max_logical_attempt_execution_cycles = execution_cycles;
    }
    const bool new_max_terminal = terminal_cycles >
        m_tcc_max_logical_attempt_terminal_cycles.value();
    if (new_max_terminal) {
        m_tcc_max_logical_attempt_terminal_cycles = terminal_cycles;
    }
    if (terminal_pretoken_cycles >
        m_tcc_max_logical_attempt_terminal_pretoken_cycles.value()) {
        m_tcc_max_logical_attempt_terminal_pretoken_cycles =
            terminal_pretoken_cycles;
    }
    if (terminal_posttoken_cycles >
        m_tcc_max_logical_attempt_terminal_posttoken_cycles.value()) {
        m_tcc_max_logical_attempt_terminal_posttoken_cycles =
            terminal_posttoken_cycles;
    }
    if (m_compose_logical_attempt_bound && committed) {
        fatal_if(!entered_commit || !m_token_hold_active,
                 "TCC context %u committed an ordinary attempt without a "
                 "complete post-token interval", m_version);
        if (m_overflow_serialized) {
            ++m_tcc_logical_attempt_posttoken_bound_overflow_exclusions;
        } else {
            const uint64_t bound = tokenHoldBoundCycles();
            m_tcc_configured_logical_terminal_posttoken_bound_cycles = bound;
            ++m_tcc_logical_attempt_posttoken_bound_checks;
            if (terminal_posttoken_cycles > bound) {
                ++m_tcc_logical_attempt_posttoken_bound_violations;
                warn("TCC context %u transaction %llu post-token terminal "
                     "phase %llu cycles exceeds configured protected-service "
                     "bound %llu cycles", m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(
                         terminal_posttoken_cycles),
                     static_cast<unsigned long long>(bound));
            }
        }
    }
    ++m_tcc_logical_attempt_phase_samples;

    LogicalAttemptBlocker blocker = LogicalAttemptBlocker::None;
    int64_t blocker_context = -1;
    uint64_t blocker_transaction = 0;
    if (committed) {
        ++m_tcc_logical_attempt_commit_terminals;
    } else {
        if (!entered_commit)
            ++m_tcc_logical_attempt_abort_before_commit;
        if (conflict || m_doomed_by_conflict) {
            blocker = LogicalAttemptBlocker::Conflict;
            ++m_tcc_logical_attempt_blocked_by_conflict;
        } else if (outstanding) {
            blocker = LogicalAttemptBlocker::OutstandingRequest;
            ++m_tcc_logical_attempt_blocked_by_outstanding;
        } else if (!entered_commit) {
            blocker = LogicalAttemptBlocker::Execution;
            ++m_tcc_logical_attempt_blocked_in_execution;
        } else if (m_timestamp_order_wait_active) {
            blocker = LogicalAttemptBlocker::TimestampOrder;
            ++m_tcc_logical_attempt_blocked_by_timestamp;
        } else if (m_retry_priority_deferral_active) {
            blocker = LogicalAttemptBlocker::RetryPriority;
            blocker_context = m_retry_priority_blocker_context;
            blocker_transaction = m_retry_priority_blocker_transaction;
            ++m_tcc_logical_attempt_blocked_by_retry_priority;
        } else if (m_conflict_commit_deferral_active) {
            blocker = LogicalAttemptBlocker::ConflictDeferral;
            ++m_tcc_logical_attempt_blocked_by_conflict_deferral;
        } else if (m_commit_data_prepare_wait_active ||
                   m_commit_prepare_waiting_for_owner ||
                   m_current_data_source_waits) {
            blocker = LogicalAttemptBlocker::DataSource;
            ++m_tcc_logical_attempt_blocked_by_data_source;
        } else if (m_packet_wait_active) {
            blocker = LogicalAttemptBlocker::PacketNetwork;
            ++m_tcc_logical_attempt_blocked_by_packet_network;
        } else if (m_fifo_queue_active || m_token_wait_active ||
                   (!m_commit_token_acquired &&
                    m_commit_service_wait_active)) {
            blocker = LogicalAttemptBlocker::CommitArbitration;
            blocker_context = m_token_blocker_context;
            blocker_transaction = m_token_blocker_transaction;
            ++m_tcc_logical_attempt_blocked_by_arbitration;
        } else if (deadline) {
            blocker = LogicalAttemptBlocker::DeadlineOther;
            ++m_tcc_logical_attempt_blocked_by_deadline_other;
        } else {
            blocker = LogicalAttemptBlocker::TerminalOther;
            ++m_tcc_logical_attempt_blocked_by_terminal_other;
        }
    }

    if (new_max_terminal) {
        m_tcc_max_logical_attempt_terminal_blocker_class =
            static_cast<uint8_t>(blocker);
        m_tcc_max_logical_attempt_terminal_blocker_context_plus_one =
            blocker_context < 0 ? 0 :
                static_cast<uint64_t>(blocker_context) + 1;
        m_tcc_max_logical_attempt_terminal_blocker_transaction =
            blocker_transaction;
    }

    DPRINTF(RubySequencer,
            "TCC_ATTEMPT_PHASE core=%u tx=%llu result=%s "
            "execution=%llu terminal=%llu terminal_pretoken=%llu "
            "terminal_posttoken=%llu total=%llu blocker=%u "
            "blocker_core=%lld blocker_tx=%llu\n", m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            committed ? "commit" : "abort",
            static_cast<unsigned long long>(execution_cycles),
            static_cast<unsigned long long>(terminal_cycles),
            static_cast<unsigned long long>(terminal_pretoken_cycles),
            static_cast<unsigned long long>(terminal_posttoken_cycles),
            static_cast<unsigned long long>(total_cycles),
            static_cast<unsigned>(blocker),
            static_cast<long long>(blocker_context),
            static_cast<unsigned long long>(blocker_transaction));
}

void
TCCSequencer::recordLogicalResponseAbort(
    bool restartable, bool entered_commit, bool conflict, bool outstanding,
    bool deadline)
{
    if (!m_logical_response_bound_check)
        return;

    fatal_if(!m_logical_response_active ||
                 m_logical_response_gap_pending ||
                 curTick() < m_begin_tick,
             "TCC context %u aborted with invalid logical timing state",
             m_version);
    const Tick attempt = curTick() - m_begin_tick;
    recordLogicalAttemptPhases(
        attempt, false, entered_commit, conflict, outstanding, deadline);
    m_logical_response_attempt_ticks = checkedBoundAdd(
        m_logical_response_attempt_ticks, attempt,
        "logical accumulated attempt ticks");
    ++m_logical_response_attempt_count;

    if (m_retry_bound_recovery_active) {
        m_logical_response_invalid_recovery_abort = true;
    } else {
        const uint64_t cycles =
            static_cast<uint64_t>(ticksToCycles(attempt));
        m_tcc_logical_attempt_cycles += cycles;
        if (cycles > m_tcc_max_logical_attempt_cycles.value())
            m_tcc_max_logical_attempt_cycles = cycles;
        ++m_tcc_logical_attempt_bound_checks;
        const uint64_t bound = logicalAttemptBoundCycles();
        if (cycles > bound) {
            ++m_tcc_logical_attempt_bound_violations;
            warn("TCC context %u logical transaction attempt %llu cycles "
                 "exceeds configured bound %llu cycles", m_version,
                 static_cast<unsigned long long>(cycles),
                 static_cast<unsigned long long>(bound));
        }
    }

    if (restartable) {
        m_logical_response_gap_pending = true;
        m_logical_response_last_abort_tick = curTick();
        armLogicalRetryGapDeadline();
        return;
    }

    ++m_tcc_logical_response_censored;
    resetLogicalResponseTiming();
}

void
TCCSequencer::armLogicalRetryGapDeadline()
{
    if (!m_enforce_logical_retry_gap_deadline)
        return;

    fatal_if(!m_logical_response_active ||
                 !m_logical_response_gap_pending || !m_tm_active ||
                 m_logical_retry_gap_deadline_armed ||
                 m_logical_retry_gap_deadline_missed ||
                 m_logical_response_last_abort_tick != curTick(),
             "TCC context %u armed an invalid logical retry-gap deadline",
             m_version);
    fatal_if(m_logical_retry_gap_deadline_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC context %u exhausted logical retry-gap generations",
             m_version);

    ++m_logical_retry_gap_deadline_generation;
    m_logical_retry_gap_deadline_armed = true;
    m_logical_retry_gap_deadline_abort_tick = curTick();
    const uint64_t generation = m_logical_retry_gap_deadline_generation;
    const Tick abort_tick = curTick();
    ++m_tcc_logical_retry_gap_deadline_arms;

    const uint64_t delay = checkedBoundAdd(
        static_cast<uint64_t>(m_bound_logical_retry_gap_cycles), 1,
        "logical retry-gap deadline edge");
    schedule(new EventFunctionWrapper(
        [this, generation, abort_tick] {
            if (!m_logical_retry_gap_deadline_armed ||
                generation != m_logical_retry_gap_deadline_generation) {
                ++m_tcc_logical_retry_gap_deadline_stale_events;
                return;
            }
            fatal_if(abort_tick != m_logical_response_last_abort_tick ||
                         abort_tick !=
                             m_logical_retry_gap_deadline_abort_tick ||
                         !m_logical_response_active ||
                         !m_logical_response_gap_pending || m_tm_active,
                     "TCC context %u reached an inconsistent logical "
                     "retry-gap deadline event", m_version);
            fatal_if(!expireLogicalRetryGapDeadline(true),
                     "TCC context %u logical retry-gap deadline event "
                     "fired before the configured bound elapsed", m_version);
        }, "TCC logical retry-gap deadline"),
        clockEdge(Cycles(delay)));
}

bool
TCCSequencer::expireLogicalRetryGapDeadline(bool asynchronous)
{
    if (!m_logical_retry_gap_deadline_armed)
        return false;

    fatal_if(!m_enforce_logical_retry_gap_deadline ||
                 !m_logical_response_active ||
                 !m_logical_response_gap_pending ||
                 (asynchronous && m_tm_active) ||
                 m_logical_response_last_abort_tick !=
                     m_logical_retry_gap_deadline_abort_tick ||
                 curTick() < m_logical_retry_gap_deadline_abort_tick,
             "TCC context %u checked an invalid logical retry-gap deadline",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(ticksToCycles(
        curTick() - m_logical_retry_gap_deadline_abort_tick));
    if (cycles <= m_bound_logical_retry_gap_cycles)
        return false;

    m_logical_retry_gap_deadline_armed = false;
    m_logical_retry_gap_deadline_missed = true;
    ++m_logical_retry_gap_deadline_generation;
    ++m_tcc_logical_retry_gap_deadline_misses;
    if (asynchronous)
        ++m_tcc_logical_retry_gap_deadline_event_misses;
    else
        ++m_tcc_logical_retry_gap_deadline_synchronous_misses;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"RETRY_GAP_DEADLINE_MISS\","
            "\"core\":%u,\"elapsed\":%llu,\"bound\":%u,"
            "\"source\":\"%s\"}\n", m_version,
            static_cast<unsigned long long>(cycles),
            m_bound_logical_retry_gap_cycles,
            asynchronous ? "event" : "TSTART");
    return true;
}

void
TCCSequencer::retireLogicalRetryGapDeadline()
{
    if (!m_enforce_logical_retry_gap_deadline)
        return;

    fatal_if((m_logical_retry_gap_deadline_armed ? 1 : 0) +
                 (m_logical_retry_gap_deadline_missed ? 1 : 0) != 1 ||
                 m_logical_retry_gap_deadline_abort_tick !=
                     m_logical_response_last_abort_tick,
             "TCC context %u restarted without one live retry-gap deadline",
             m_version);
    if (m_logical_retry_gap_deadline_armed &&
        expireLogicalRetryGapDeadline(false)) {
        // The TSTART event won a same-tick race with the watchdog.
    }
    if (!m_logical_retry_gap_deadline_missed) {
        ++m_tcc_logical_retry_gap_deadline_met_restarts;
        m_logical_retry_gap_deadline_armed = false;
        ++m_logical_retry_gap_deadline_generation;
    }
    m_logical_retry_gap_deadline_missed = false;
    m_logical_retry_gap_deadline_abort_tick = 0;
}

void
TCCSequencer::finishLogicalResponseCommit()
{
    if (!m_logical_response_bound_check)
        return;

    fatal_if(!m_logical_response_active ||
                 m_logical_response_gap_pending ||
                 curTick() < m_begin_tick,
             "TCC context %u committed with invalid logical timing state",
             m_version);
    const bool recovery = m_retry_bound_recovery_active;
    const Tick final_attempt = curTick() - m_begin_tick;
    Tick recovery_ticks = 0;
    if (recovery) {
        fatal_if(!m_retry_bound_recovery_token_acquired ||
                     !m_retry_bound_recovery_token_request_seen ||
                     !m_retry_bound_recovery_commit_seen,
                 "TCC context %u completed a logical recovery without all "
                 "recovery markers", m_version);
        recovery_ticks = final_attempt;
    } else {
        recordLogicalAttemptPhases(
            final_attempt, true, true, false, false, false);
        m_logical_response_attempt_ticks = checkedBoundAdd(
            m_logical_response_attempt_ticks, final_attempt,
            "logical final ordinary-attempt ticks");
        ++m_logical_response_attempt_count;
        const uint64_t cycles =
            static_cast<uint64_t>(ticksToCycles(final_attempt));
        m_tcc_logical_attempt_cycles += cycles;
        if (cycles > m_tcc_max_logical_attempt_cycles.value())
            m_tcc_max_logical_attempt_cycles = cycles;
        ++m_tcc_logical_attempt_bound_checks;
        const uint64_t bound = logicalAttemptBoundCycles();
        if (cycles > bound) {
            ++m_tcc_logical_attempt_bound_violations;
            warn("TCC context %u final ordinary attempt %llu cycles exceeds "
                 "configured bound %llu cycles", m_version,
                 static_cast<unsigned long long>(cycles),
                 static_cast<unsigned long long>(bound));
        }
    }

    const Tick accounted_attempt_gap = checkedBoundAdd(
        m_logical_response_attempt_ticks, m_logical_response_gap_ticks,
        "logical attempt + retry-gap ticks");
    const Tick accounted = checkedBoundAdd(
        accounted_attempt_gap, recovery_ticks,
        "logical attempts/gaps + recovery ticks");
    const Tick total = curTick() - m_logical_response_start_tick;
    ++m_tcc_logical_response_accounting_checks;
    if (accounted != total) {
        ++m_tcc_logical_response_accounting_violations;
        fatal("TCC context %u logical response accounting mismatch: "
              "attempts=%llu gaps=%llu recovery=%llu total=%llu",
              m_version,
              static_cast<unsigned long long>(
                  m_logical_response_attempt_ticks),
              static_cast<unsigned long long>(m_logical_response_gap_ticks),
              static_cast<unsigned long long>(recovery_ticks),
              static_cast<unsigned long long>(total));
    }
    fatal_if(m_logical_response_gap_count != m_logical_retry_aborts ||
                 m_logical_response_attempt_count !=
                     m_logical_retry_aborts + (recovery ? 0 : 1),
             "TCC context %u logical response count mismatch: attempts=%llu "
             "gaps=%llu aborts=%llu recovery=%d", m_version,
             static_cast<unsigned long long>(
                 m_logical_response_attempt_count),
             static_cast<unsigned long long>(m_logical_response_gap_count),
             static_cast<unsigned long long>(m_logical_retry_aborts),
             recovery);

    if (m_logical_response_invalid_recovery_abort) {
        ++m_tcc_logical_response_recovery_abort_exclusions;
        resetLogicalResponseTiming();
        return;
    }
    if (m_logical_retry_aborts > m_bound_retry_aborts) {
        ++m_tcc_logical_response_retry_bound_exclusions;
        resetLogicalResponseTiming();
        return;
    }
    fatal_if((recovery &&
                  m_logical_retry_aborts != m_bound_retry_aborts) ||
                 (!recovery &&
                  m_logical_retry_aborts >= m_bound_retry_aborts),
             "TCC context %u logical response ended on the wrong attempt "
             "class for abort count %llu and bound %u", m_version,
             static_cast<unsigned long long>(m_logical_retry_aborts),
             m_bound_retry_aborts);

    const uint64_t cycles = static_cast<uint64_t>(ticksToCycles(total));
    m_tcc_logical_response_cycles += cycles;
    if (cycles > m_tcc_max_logical_response_cycles.value())
        m_tcc_max_logical_response_cycles = cycles;
    ++m_tcc_logical_response_samples;
    if (recovery)
        ++m_tcc_logical_response_recovery_samples;
    else
        ++m_tcc_logical_response_ordinary_samples;
    ++m_tcc_logical_response_bound_checks;
    const uint64_t bound = static_cast<uint64_t>(
        m_tcc_configured_logical_response_bound_cycles.value());
    if (cycles > bound) {
        ++m_tcc_logical_response_bound_violations;
        warn("TCC context %u logical response %llu cycles exceeds "
             "configured composed bound %llu cycles", m_version,
             static_cast<unsigned long long>(cycles),
             static_cast<unsigned long long>(bound));
    }
    DPRINTF(RubySequencer,
            "TCC_LOGICAL_RESPONSE core=%u attempts=%llu gaps=%llu "
            "recovery=%d cycles=%llu bound=%llu\n", m_version,
            static_cast<unsigned long long>(
                m_logical_response_attempt_count),
            static_cast<unsigned long long>(m_logical_response_gap_count),
            recovery, static_cast<unsigned long long>(cycles),
            static_cast<unsigned long long>(bound));
    resetLogicalResponseTiming();
}

void
TCCSequencer::resetLogicalResponseTiming()
{
    if (m_logical_retry_gap_deadline_armed ||
        m_logical_retry_gap_deadline_missed) {
        fatal_if(m_logical_retry_gap_deadline_generation ==
                     std::numeric_limits<uint64_t>::max(),
                 "TCC context %u exhausted logical retry-gap generations",
                 m_version);
        ++m_logical_retry_gap_deadline_generation;
    }
    m_logical_response_active = false;
    m_logical_response_gap_pending = false;
    m_logical_response_invalid_recovery_abort = false;
    m_logical_response_start_tick = 0;
    m_logical_response_last_abort_tick = 0;
    m_logical_response_attempt_ticks = 0;
    m_logical_response_gap_ticks = 0;
    m_logical_response_attempt_count = 0;
    m_logical_response_gap_count = 0;
    m_logical_retry_gap_deadline_armed = false;
    m_logical_retry_gap_deadline_missed = false;
    m_logical_retry_gap_deadline_abort_tick = 0;
    m_logical_retry_gap_schedule_seen = false;
    m_logical_retry_gap_event_seen = false;
    m_logical_retry_gap_ready_seen = false;
    m_logical_retry_gap_schedule_tick = 0;
    m_logical_retry_gap_event_tick = 0;
    m_logical_retry_gap_ready_tick = 0;
    m_logical_retry_gap_suspend_wait_ticks.fill(0);
    m_logical_retry_gap_suspend_wait_open = false;
    m_logical_retry_gap_suspend_wait_class = 0;
    m_logical_retry_gap_suspend_wait_start_tick = 0;
}

bool
TCCSequencer::tccCommitReadyReadConflict(
    const std::set<Addr> &write_lines) const
{
    if (!tmCommitWaiting() || m_commit_token_acquired || m_doomed)
        return false;
    for (Addr line : write_lines) {
        if (readSetContains(line))
            return true;
    }
    return false;
}

bool
TCCSequencer::tccRetryPriorityBlocks(
    const std::set<Addr> &write_lines) const
{
    if (!m_tm_active || m_doomed ||
        !m_conflict_progress_pending ||
        m_consecutive_conflict_aborts < m_retry_priority_min_aborts) {
        return false;
    }
    const uint64_t retry_instructions =
        currentInstructionCount() - m_begin_instruction;
    const uint64_t progress_limit = m_first_conflict_age_instructions >
            std::numeric_limits<uint64_t>::max() -
                m_retry_priority_progress_margin_instructions
        ? std::numeric_limits<uint64_t>::max()
        : m_first_conflict_age_instructions +
            m_retry_priority_progress_margin_instructions;
    if (retry_instructions > progress_limit)
        return false;
    if (m_retry_priority_exclusive)
        return true;
    for (Addr line : write_lines) {
        if (readSetContains(line))
            return true;
    }
    return false;
}


void
TCCSequencer::validateTransactionState(const char *where) const
{
    const bool owns_global =
        m_ruby_system->tccCommitOwnedBy(m_version);
    const bool queued_global =
        m_ruby_system->tccCommitQueued(m_version);
    Tick sampled_suspend_ticks = 0;
    for (Tick ticks : m_logical_retry_gap_suspend_wait_ticks)
        sampled_suspend_ticks += ticks;
    fatal_if(m_logical_retry_aborts !=
                 m_logical_retry_conflict_aborts +
                     m_logical_retry_deadline_aborts,
             "TCC invariant failure at %s: context %u logical retry-abort "
             "accounting diverged", where, m_version);
    fatal_if(m_retry_abort_bound_violation_recorded &&
                 (!m_retry_abort_bound_check ||
                  m_logical_retry_aborts <= m_bound_retry_aborts),
             "TCC invariant failure at %s: context %u retained an invalid "
             "retry-bound violation", where, m_version);
    fatal_if(!m_logical_response_bound_check &&
                 (m_logical_response_active ||
                  m_logical_response_gap_pending ||
                  m_logical_response_invalid_recovery_abort ||
                  m_logical_retry_gap_deadline_armed ||
                  m_logical_retry_gap_deadline_missed ||
                  m_logical_retry_gap_deadline_abort_tick ||
                  m_logical_response_start_tick ||
                  m_logical_response_last_abort_tick ||
                  m_logical_response_attempt_ticks ||
                  m_logical_response_gap_ticks ||
                  m_logical_response_attempt_count ||
                  m_logical_response_gap_count ||
                  m_logical_retry_gap_schedule_seen ||
                  m_logical_retry_gap_event_seen ||
                  m_logical_retry_gap_ready_seen ||
                  m_logical_retry_gap_schedule_tick ||
                  m_logical_retry_gap_event_tick ||
                  m_logical_retry_gap_ready_tick ||
                  m_logical_retry_gap_suspend_wait_open ||
                  sampled_suspend_ticks ||
                  m_logical_retry_gap_suspend_wait_start_tick),
             "TCC invariant failure at %s: context %u retained logical "
             "timing state while checking is disabled", where, m_version);
    fatal_if((!m_logical_response_gap_pending &&
                  (m_logical_retry_gap_schedule_seen ||
                   m_logical_retry_gap_event_seen ||
                   m_logical_retry_gap_ready_seen ||
                   m_logical_retry_gap_schedule_tick ||
                   m_logical_retry_gap_event_tick ||
                   m_logical_retry_gap_ready_tick ||
                   m_logical_retry_gap_suspend_wait_open ||
                   sampled_suspend_ticks ||
                   m_logical_retry_gap_suspend_wait_start_tick)) ||
                 (m_logical_retry_gap_event_seen &&
                  !m_logical_retry_gap_schedule_seen) ||
                 (m_logical_retry_gap_ready_seen &&
                  !m_logical_retry_gap_event_seen) ||
                 (!m_logical_retry_gap_schedule_seen &&
                  m_logical_retry_gap_schedule_tick) ||
                 (!m_logical_retry_gap_event_seen &&
                  m_logical_retry_gap_event_tick) ||
                 (!m_logical_retry_gap_ready_seen &&
                  m_logical_retry_gap_ready_tick) ||
                 (m_logical_retry_gap_suspend_wait_open &&
                  (!m_logical_retry_gap_event_seen ||
                   m_logical_retry_gap_ready_seen ||
                   m_logical_retry_gap_suspend_wait_start_tick <
                       m_logical_retry_gap_event_tick)) ||
                 (!m_logical_retry_gap_suspend_wait_open &&
                  m_logical_retry_gap_suspend_wait_start_tick) ||
                 (m_logical_retry_gap_schedule_seen &&
                  m_logical_retry_gap_schedule_tick <
                      m_logical_response_last_abort_tick) ||
                 (m_logical_retry_gap_event_seen &&
                  m_logical_retry_gap_event_tick <
                      m_logical_retry_gap_schedule_tick) ||
                 (m_logical_retry_gap_ready_seen &&
                  m_logical_retry_gap_ready_tick <
                      m_logical_retry_gap_event_tick),
             "TCC invariant failure at %s: context %u retained invalid "
             "retry-gap phase markers", where, m_version);
    fatal_if(!m_enforce_logical_retry_gap_deadline &&
                 (m_logical_retry_gap_deadline_armed ||
                  m_logical_retry_gap_deadline_missed ||
                  m_logical_retry_gap_deadline_abort_tick),
             "TCC invariant failure at %s: context %u retained retry-gap "
             "deadline state while enforcement is disabled", where,
             m_version);
    fatal_if(!m_enforce_logical_execution_deadline &&
                 (m_logical_execution_deadline_armed ||
                  m_logical_execution_deadline_start_tick),
             "TCC invariant failure at %s: context %u retained execution "
             "deadline state while enforcement is disabled", where,
             m_version);
    fatal_if(m_logical_execution_deadline_armed &&
                 (!m_tm_active || !m_execution_phase_active ||
                  m_commit_waiting || m_retry_bound_recovery_active ||
                  m_logical_execution_deadline_start_tick != m_begin_tick ||
                  m_begin_tick > curTick()),
             "TCC invariant failure at %s: context %u retained an invalid "
             "logical execution deadline", where, m_version);
    fatal_if(!m_logical_execution_deadline_armed &&
                 m_logical_execution_deadline_start_tick,
             "TCC invariant failure at %s: context %u retained an execution "
             "deadline tick without an armed watchdog", where, m_version);
    fatal_if(m_enforce_logical_execution_deadline && m_tm_active &&
                 m_execution_phase_active &&
                 !m_retry_bound_recovery_active &&
                 !m_logical_execution_deadline_armed,
             "TCC invariant failure at %s: context %u has an unprotected "
             "ordinary execution phase", where, m_version);
    fatal_if(!m_enforce_logical_terminal_pretoken_deadline &&
                 (m_logical_terminal_pretoken_deadline_armed ||
                  m_logical_terminal_pretoken_deadline_start_tick),
             "TCC invariant failure at %s: context %u retained pre-token "
             "terminal deadline state while enforcement is disabled", where,
             m_version);
    fatal_if(m_logical_terminal_pretoken_deadline_armed &&
                 (!m_tm_active || !m_commit_waiting ||
                  m_commit_token_acquired || m_commit_data_sent ||
                  m_retry_bound_recovery_active ||
                  m_logical_terminal_pretoken_deadline_start_tick !=
                      m_commit_attempt_tick ||
                  m_commit_attempt_tick > curTick()),
             "TCC invariant failure at %s: context %u retained an invalid "
             "logical pre-token terminal deadline", where, m_version);
    fatal_if(!m_logical_terminal_pretoken_deadline_armed &&
                 m_logical_terminal_pretoken_deadline_start_tick,
             "TCC invariant failure at %s: context %u retained a pre-token "
             "terminal deadline tick without an armed watchdog", where,
             m_version);
    fatal_if(m_enforce_logical_terminal_pretoken_deadline && m_tm_active &&
                 m_commit_waiting && !m_commit_token_acquired &&
                 !m_retry_bound_recovery_active &&
                 !m_logical_terminal_pretoken_deadline_armed,
             "TCC invariant failure at %s: context %u has an unprotected "
             "ordinary pre-token terminal phase", where, m_version);
    fatal_if(!m_fail_stop_protected_service_deadlines &&
                 (m_protected_token_deadline_armed ||
                  m_protected_token_deadline_start_tick ||
                  m_protected_service_phase != ProtectedServicePhase::None ||
                  m_protected_service_phase_start_tick ||
                  m_protected_service_phase_bound_cycles),
             "TCC invariant failure at %s: context %u retained protected "
             "service state while monitoring is disabled", where, m_version);
    fatal_if(m_protected_token_deadline_armed &&
                 (!m_tm_active || !m_commit_waiting ||
                  !m_commit_token_acquired || !m_token_hold_active ||
                  m_retry_bound_recovery_active || m_overflow_serialized ||
                  !owns_global ||
                  m_protected_token_deadline_start_tick !=
                      m_token_hold_start_tick),
             "TCC invariant failure at %s: context %u retained an invalid "
             "protected token deadline", where, m_version);
    fatal_if(m_protected_service_phase != ProtectedServicePhase::None &&
                 (!m_protected_token_deadline_armed || !owns_global),
             "TCC invariant failure at %s: context %u retained an invalid "
             "protected service phase", where, m_version);
    fatal_if(m_protected_service_phase == ProtectedServicePhase::None &&
                 (m_protected_service_phase_start_tick ||
                  m_protected_service_phase_bound_cycles),
             "TCC invariant failure at %s: context %u retained a stale "
             "protected service deadline", where, m_version);
    fatal_if(m_enforce_logical_retry_gap_deadline &&
                 (m_logical_response_gap_pending !=
                      (m_logical_retry_gap_deadline_armed ||
                       m_logical_retry_gap_deadline_missed) ||
                  (m_logical_retry_gap_deadline_armed &&
                   m_logical_retry_gap_deadline_missed) ||
                  ((m_logical_retry_gap_deadline_armed ||
                    m_logical_retry_gap_deadline_missed) &&
                   (!m_logical_response_active || m_tm_active ||
                    m_logical_retry_gap_deadline_abort_tick !=
                        m_logical_response_last_abort_tick))),
             "TCC invariant failure at %s: context %u retained invalid "
             "logical retry-gap deadline state", where, m_version);
    fatal_if(m_logical_response_active &&
                 (m_logical_response_start_tick > curTick() ||
                  m_logical_response_attempt_count !=
                      m_logical_retry_aborts ||
                  (m_logical_response_gap_pending &&
                   (m_tm_active ||
                    m_logical_response_gap_count + 1 !=
                        m_logical_retry_aborts)) ||
                  (!m_logical_response_gap_pending &&
                   m_logical_response_gap_count !=
                       m_logical_retry_aborts)),
             "TCC invariant failure at %s: context %u retained invalid "
             "logical response accounting state", where, m_version);
    fatal_if(!m_logical_response_active &&
                 (m_logical_response_gap_pending ||
                  m_logical_response_invalid_recovery_abort ||
                  m_logical_response_start_tick ||
                  m_logical_response_last_abort_tick ||
                  m_logical_response_attempt_ticks ||
                  m_logical_response_gap_ticks ||
                  m_logical_response_attempt_count ||
                  m_logical_response_gap_count),
             "TCC invariant failure at %s: context %u retained fields for "
             "an inactive logical timing episode", where, m_version);
    fatal_if(m_retry_bound_recovery_active &&
                 (!m_enforce_retry_abort_bound || !m_tm_active ||
                  m_logical_retry_aborts < m_bound_retry_aborts),
             "TCC invariant failure at %s: context %u retained an invalid "
             "retry-bound recovery attempt", where, m_version);
    fatal_if(m_retry_bound_recovery_token_acquired &&
                 (!m_retry_bound_recovery_active ||
                  !m_commit_token_acquired),
             "TCC invariant failure at %s: context %u retained recovery "
             "ownership without the commit token", where, m_version);
    fatal_if(m_retry_bound_recovery_waiting &&
                 (!m_retry_bound_recovery_active ||
                  m_retry_bound_recovery_token_acquired ||
                  !m_retry_bound_recovery_token_request_seen),
             "TCC invariant failure at %s: context %u retained invalid "
             "recovery-wait state", where, m_version);
    fatal_if(m_retry_bound_recovery_token_request_seen &&
                 !m_retry_bound_recovery_active,
             "TCC invariant failure at %s: context %u retained a recovery "
             "request marker outside recovery", where, m_version);
    fatal_if(!m_retry_bound_recovery_token_request_seen &&
                 (m_retry_bound_recovery_token_request_tick ||
                  m_retry_bound_recovery_token_acquire_tick ||
                  m_retry_bound_recovery_commit_tick),
             "TCC invariant failure at %s: context %u retained recovery "
             "ticks without a request marker", where, m_version);
    fatal_if(m_retry_bound_recovery_token_acquired &&
                 (!m_retry_bound_recovery_token_request_seen ||
                  m_retry_bound_recovery_token_acquire_tick <
                      m_retry_bound_recovery_token_request_tick),
             "TCC invariant failure at %s: context %u retained invalid "
             "recovery acquisition timing", where, m_version);
    fatal_if(m_retry_bound_recovery_commit_seen &&
                 (!m_retry_bound_recovery_token_acquired ||
                  m_retry_bound_recovery_commit_tick <
                      m_retry_bound_recovery_token_acquire_tick),
             "TCC invariant failure at %s: context %u retained invalid "
             "recovery commit timing", where, m_version);
    fatal_if(m_commit_token_acquired != owns_global,
             "TCC invariant failure at %s: local/global commit ownership "
             "disagree for context %u", where, m_version);
    fatal_if(m_ruby_system->tccFairCommitArbiter() &&
             m_fifo_queue_active != queued_global,
             "TCC invariant failure at %s: local/global FIFO state "
             "disagree for context %u", where, m_version);
    fatal_if(m_fifo_admission_valid &&
                 !m_ruby_system->tccFairCommitArbiter(),
             "TCC invariant failure at %s: context %u retained FIFO "
             "admission state under a non-FIFO arbiter", where, m_version);
    fatal_if(m_fifo_queue_active && !m_fifo_admission_valid,
             "TCC invariant failure at %s: context %u is queued without "
             "persistent FIFO admission state", where, m_version);
    fatal_if(m_fifo_idle_head_admission && !m_fifo_queue_active,
             "TCC invariant failure at %s: context %u retained idle-head "
             "metadata outside the FIFO", where, m_version);
    fatal_if(m_fifo_idle_head_deadline_armed &&
                 (!m_enforce_idle_head_to_grant_deadline ||
                  !m_tm_active || !m_commit_waiting ||
                  !m_fifo_queue_active || !m_fifo_admission_valid ||
                  !m_fifo_idle_head_admission || m_commit_token_acquired ||
                  m_commit_data_sent || m_commit_publish_sent ||
                  m_commit_release_sent ||
                  m_fifo_idle_head_deadline_admission_tick !=
                      m_fifo_admission_tick),
             "TCC invariant failure at %s: context %u retained an invalid "
             "idle-head deadline", where, m_version);
    fatal_if(m_enforce_idle_head_to_grant_deadline &&
                 ((tccFifoRuntimeDeadlineEligible() &&
                   m_fifo_idle_head_admission !=
                       m_fifo_idle_head_deadline_armed) ||
                  (!tccFifoRuntimeDeadlineEligible() &&
                   m_fifo_idle_head_deadline_armed)),
             "TCC invariant failure at %s: context %u idle-head marker and "
             "deadline state disagree", where, m_version);
    fatal_if(m_fifo_handoff_deadline_armed &&
                 (!m_enforce_release_to_grant_deadline ||
                  !m_tm_active || !m_commit_waiting ||
                  !m_fifo_queue_active || !m_fifo_admission_valid ||
                  m_fifo_idle_head_deadline_armed ||
                  m_commit_token_acquired || m_commit_data_sent ||
                  m_commit_publish_sent || m_commit_release_sent ||
                  m_fifo_handoff_deadline_start_tick > curTick()),
             "TCC invariant failure at %s: context %u retained an invalid "
             "FIFO handoff deadline", where, m_version);
    fatal_if(m_fifo_admission_valid && m_fifo_admission_tick > curTick(),
             "TCC invariant failure at %s: context %u has a future FIFO "
             "admission tick", where, m_version);

    if (m_tm_active) {
        fatal_if(!m_write_overflowed &&
                     m_write_lines.size() > m_write_set_capacity,
                 "TCC invariant failure at %s: non-overflow write set "
                 "exceeds configured line capacity for context %u",
                 where, m_version);
        fatal_if(m_last_terminal_serial == m_transaction_serial,
                 "TCC invariant failure at %s: terminal transaction remains "
                 "active on context %u", where, m_version);
        fatal_if(m_commit_token_acquired &&
                 !m_commit_waiting && !m_overflow_serialized &&
                 !m_retry_bound_recovery_token_acquired,
                 "TCC invariant failure at %s: context %u owns commit token "
                 "outside commit wait or overflow serialization",
                 where, m_version);
        fatal_if(m_commit_token_acquired && m_commit_waiting &&
                     !m_overflow_serialized &&
                     !m_retry_bound_recovery_token_acquired &&
                     !m_commit_data_prepared,
                 "TCC invariant failure at %s: non-overflow context %u owns "
                 "the token before commit data is prepared", where,
                 m_version);
        fatal_if(m_commit_service_wait_active &&
                     (!m_commit_waiting || !m_commit_data_prepared),
                 "TCC invariant failure at %s: context %u has service wait "
                 "without ready commit data", where, m_version);
        fatal_if(m_commit_data_prepare_wait_active &&
                     (!m_commit_waiting || m_commit_data_prepared),
                 "TCC invariant failure at %s: context %u has an invalid "
                 "commit-data preparation wait", where, m_version);
        fatal_if(m_test_pretoken_delay_active &&
                     (!m_commit_waiting || !m_commit_data_prepared ||
                      m_commit_token_acquired || m_commit_data_sent ||
                      !m_test_pretoken_delay_consumed),
                 "TCC invariant failure at %s: context %u has an invalid "
                 "verification pre-token delay", where, m_version);
        fatal_if(m_commit_prepare_waiting_for_owner &&
                     (!m_commit_waiting || m_commit_data_prepared ||
                      m_commit_data_source_retry_scheduled),
                 "TCC invariant failure at %s: context %u has an invalid "
                 "event-driven owner wait", where, m_version);
        fatal_if(m_commit_data_source_retry_scheduled &&
                     (m_commit_data_prepared || m_commit_data_sent),
                 "TCC invariant failure at %s: context %u retained a stale "
                 "commit-data retry", where, m_version);
        fatal_if(m_commit_data_prepared &&
                     (!m_commit_waiting ||
                      m_prepared_commit_lines.size() != m_write_lines.size() ||
                      m_prepared_packet_bytes !=
                          m_write_lines.size() *
                              (m_ruby_system->getBlockSizeBytes() +
                               sizeof(Addr))),
                 "TCC invariant failure at %s: context %u has an incomplete "
                 "prepared commit snapshot", where, m_version);
        fatal_if(!m_commit_data_prepared &&
                     (m_prepared_commit_sequence ||
                      m_prepared_packet_bytes ||
                      !m_prepared_commit_lines.empty() ||
                      !m_prepared_commit_versions.empty()),
                 "TCC invariant failure at %s: context %u retained a "
                 "snapshot without commit-data readiness", where,
                 m_version);
        for (Addr line : m_write_lines) {
            fatal_if(m_commit_data_prepared &&
                         !m_prepared_commit_lines.count(line),
                     "TCC invariant failure at %s: context %u prepared "
                     "snapshot is missing line %#llx", where, m_version,
                     static_cast<unsigned long long>(line));
        }
        for (const auto &entry : m_prepared_commit_versions) {
            const Addr line = entry.first;
            fatal_if(!m_prepared_commit_lines.count(line),
                     "TCC invariant failure at %s: context %u retained a "
                     "version for unprepared line %#llx", where, m_version,
                     static_cast<unsigned long long>(line));
        }
        fatal_if(m_bounded_commit_prepare &&
                     m_current_commit_prepare_failures >
                         m_commit_prepare_retry_budget,
                 "TCC invariant failure at %s: context %u retained %llu "
                 "commit-prepare failures beyond budget %u",
                 where, m_version,
                 static_cast<unsigned long long>(
                     m_current_commit_prepare_failures),
                 m_commit_prepare_retry_budget);
        fatal_if((m_commit_data_sent || m_commit_publish_sent ||
                  m_commit_release_sent) && !m_commit_token_acquired,
                 "TCC invariant failure at %s: context %u has an active "
                 "commit-data phase without the token", where, m_version);
        fatal_if(m_commit_publish_sent && !m_commit_data_sent,
                 "TCC invariant failure at %s: publish preceded data collect",
                 where);
        fatal_if(m_commit_data_sent && !m_commit_packet_ready,
                 "TCC invariant failure at %s: commit data preceded packet "
                 "readiness", where);
        fatal_if((m_commit_packet_ready || m_commit_data_sent) &&
                     !m_commit_data_prepared,
                 "TCC invariant failure at %s: commit path preceded data "
                 "preparation", where);
        fatal_if(m_commit_packet_ready &&
                     m_commit_packet_bytes !=
                         m_write_lines.size() *
                             (m_ruby_system->getBlockSizeBytes() +
                              sizeof(Addr)),
                 "TCC invariant failure at %s: write-set packet size changed "
                 "after commit readiness on context %u", where, m_version);
        fatal_if(m_commit_release_sent && !m_commit_publish_sent,
                 "TCC invariant failure at %s: release preceded publish",
                 where);
        fatal_if(m_commit_install_wait_active !=
                     (m_commit_install_acks_pending != 0),
                 "TCC invariant failure at %s: install timer/ACK state "
                 "disagree for context %u", where, m_version);
        fatal_if(m_commit_l1_publish_wait_active !=
                     (m_commit_publish_acks_pending != 0),
                 "TCC invariant failure at %s: L1 publish timer/ACK state "
                 "disagree for context %u", where, m_version);
        fatal_if(m_commit_control_gap != CommitControlGap::None &&
                     (!m_commit_waiting || !m_commit_token_acquired),
                 "TCC invariant failure at %s: context %u has a commit "
                 "control gap without owning the commit path",
                 where, m_version);
        return;
    }

    fatal_if(m_commit_waiting || m_commit_service_wait_active ||
             m_commit_token_acquired || m_doomed ||
             m_doomed_by_conflict || m_overflow_serialized ||
             m_io_serialized ||
             m_retry_bound_recovery_active ||
             m_retry_bound_recovery_token_acquired ||
             m_retry_bound_recovery_waiting ||
             m_retry_bound_recovery_token_request_seen ||
             m_retry_bound_recovery_commit_seen ||
             m_retry_bound_recovery_token_request_tick ||
             m_retry_bound_recovery_token_acquire_tick ||
             m_retry_bound_recovery_commit_tick ||
             m_overflow_waiting || m_commit_packet_ready ||
             m_commit_packet_bytes ||
             m_commit_data_prepared || m_prepared_commit_sequence ||
             m_prepared_packet_bytes || m_commit_data_sent ||
             m_test_pretoken_delay_active ||
             m_test_pretoken_delay_consumed ||
             m_commit_data_source_retry_scheduled ||
             m_commit_data_prepare_wait_active ||
             m_commit_prepare_waiting_for_owner ||
             m_current_commit_prepare_failures ||
             m_commit_publish_sent || m_commit_release_sent ||
             m_commit_data_acks_pending || m_commit_install_acks_pending ||
             m_commit_publish_acks_pending || m_commit_release_acks_pending ||
             m_commit_install_wait_active ||
             m_commit_l1_publish_wait_active ||
             m_fifo_queue_active || m_fifo_admission_valid ||
             m_fifo_idle_head_admission ||
             m_fifo_idle_head_deadline_armed ||
             m_fifo_idle_head_deadline_admission_tick ||
             m_fifo_handoff_deadline_armed ||
             m_fifo_handoff_from_token_release ||
             m_fifo_head_transfer_seen ||
             m_fifo_handoff_deadline_start_tick ||
             m_token_hold_active ||
             m_protected_token_deadline_armed ||
             m_protected_token_deadline_start_tick ||
             m_protected_service_phase != ProtectedServicePhase::None ||
             m_protected_service_phase_start_tick ||
             m_protected_service_phase_bound_cycles ||
             !m_read_versions.empty() || !m_read_victim.empty() ||
             !m_write_buffer.empty() ||
             !m_write_lines.empty() || !m_prepared_commit_lines.empty() ||
             !m_prepared_commit_versions.empty(),
             "TCC invariant failure at %s: inactive context %u retains "
             "transaction state", where, m_version);
}

void
TCCSequencer::recordTerminalEvent()
{
    fatal_if(!m_tm_active,
             "TCC invariant failure: terminal event on inactive context %u",
             m_version);
    fatal_if(m_last_terminal_serial == m_transaction_serial,
             "TCC invariant failure: duplicate terminal event for context %u "
             "transaction %llu", m_version,
             static_cast<unsigned long long>(m_transaction_serial));
    m_last_terminal_serial = m_transaction_serial;
}

void
TCCSequencer::clearTransaction(bool committed)
{
    fatal_if(m_overflow_packet || !m_overflow_segments.empty() ||
                 m_overflow_segment_inflight || m_overflow_packet_ready,
             "TCC context %u cleared before overflow memory acknowledgement",
             m_version);
    fatal_if(m_logical_execution_deadline_armed ||
                 m_logical_execution_deadline_start_tick,
             "TCC context %u cleared a transaction with a live logical "
             "execution deadline", m_version);
    fatal_if(m_logical_terminal_pretoken_deadline_armed ||
                 m_logical_terminal_pretoken_deadline_start_tick,
             "TCC context %u cleared a transaction with a live logical "
             "pre-token terminal deadline", m_version);
    finishRetryBoundRecoveryTiming(committed);
    finishExecutionPhase();
    finishTokenWait();
    finishTokenHold(committed);
    fatal_if(m_protected_token_deadline_armed ||
                 m_protected_service_phase != ProtectedServicePhase::None,
             "TCC context %u cleared a transaction with an active protected "
             "service deadline", m_version);
    finishPacketWait();
    finishTimestampOrderWait();
    finishConflictCommitDeferral();
    finishRetryPriorityDeferral();
    finishCommitDataPrepareWait();
    m_ruby_system->tccEndNetworkHold(m_version);
    m_ruby_system->tccCancelCommit(m_version);
    fatal_if(m_fifo_idle_head_deadline_armed,
             "TCC context %u retained an idle-head deadline after FIFO "
             "cancellation", m_version);
    fatal_if(m_fifo_handoff_deadline_armed,
             "TCC context %u retained a handoff deadline after FIFO "
             "cancellation", m_version);
    if (m_ordered)
        m_ruby_system->tccUnregisterOrdered(m_sequence, m_phase);
    m_tm_active = false;
    m_doomed = false;
    m_doomed_by_conflict = false;
    m_commit_waiting = false;
    m_commit_service_wait_active = false;
    m_commit_token_acquired = false;
    m_conflict_commit_deferral_active = false;
    m_retry_priority_deferral_active = false;
    m_execution_phase_active = false;
    m_token_wait_active = false;
    m_token_hold_active = false;
    m_packet_wait_active = false;
    m_fifo_queue_active = false;
    m_fifo_admission_valid = false;
    m_fifo_idle_head_admission = false;
    m_fifo_idle_head_deadline_armed = false;
    m_fifo_handoff_deadline_armed = false;
    m_fifo_handoff_from_token_release = false;
    m_fifo_head_transfer_seen = false;
    m_overflow_serialized = false;
    m_io_serialized = false;
    m_retry_bound_recovery_active = false;
    m_retry_bound_recovery_token_acquired = false;
    m_retry_bound_recovery_waiting = false;
    m_retry_bound_recovery_token_request_seen = false;
    m_retry_bound_recovery_commit_seen = false;
    m_overflow_waiting = false;
    m_network_waiting = false;
    m_compat_write_waiting = false;
    m_overflow_quiescence_retry_scheduled = false;
    m_read_overflowed = false;
    m_write_overflowed = false;
    m_write_through_active = false;
    m_overflow_segment_index = 0;
    m_write_byte_overflowed = false;
    m_write_line_overflowed = false;
    m_ordered = false;
    m_commit_packet_ready = false;
    m_commit_packet_bytes = 0;
    m_commit_data_prepared = false;
    m_test_pretoken_delay_active = false;
    m_test_pretoken_delay_consumed = false;
    m_prepared_commit_sequence = 0;
    m_prepared_packet_bytes = 0;
    m_commit_data_sent = false;
    m_commit_data_source_retry_scheduled = false;
    m_commit_data_prepare_wait_active = false;
    m_commit_prepare_waiting_for_owner = false;
    m_commit_data_source_retry_serial = 0;
    m_commit_data_prepare_wait_start_tick = 0;
    m_commit_publish_sent = false;
    m_commit_release_sent = false;
    m_commit_install_wait_active = false;
    m_commit_l1_publish_wait_active = false;
    m_commit_data_acks_pending = 0;
    m_commit_install_acks_pending = 0;
    m_commit_publish_acks_pending = 0;
    m_commit_release_acks_pending = 0;
    m_commit_data_order = 0;
    m_commit_data_wait_start_tick = 0;
    m_commit_publish_wait_start_tick = 0;
    m_commit_release_wait_start_tick = 0;
    m_commit_install_completion_tick = 0;
    m_commit_l1_publish_completion_tick = 0;
    m_token_wait_start_tick = 0;
    m_token_hold_start_tick = 0;
    m_retry_bound_recovery_token_request_tick = 0;
    m_retry_bound_recovery_token_acquire_tick = 0;
    m_retry_bound_recovery_commit_tick = 0;
    m_logical_execution_deadline_armed = false;
    m_logical_execution_deadline_start_tick = 0;
    m_logical_terminal_pretoken_deadline_armed = false;
    m_logical_terminal_pretoken_deadline_start_tick = 0;
    m_packet_wait_start_tick = 0;
    m_commit_service_wait_start_tick = 0;
    m_fifo_enqueue_tick = 0;
    m_fifo_grant_ready_tick = 0;
    m_fifo_admission_tick = 0;
    m_fifo_idle_head_deadline_admission_tick = 0;
    m_fifo_handoff_deadline_start_tick = 0;
    m_fifo_requests_ahead = 0;
    m_token_blocker_context = -1;
    m_token_blocker_transaction = 0;
    m_token_blocker_start_tick = 0;
    m_retry_priority_blocker_context = -1;
    m_retry_priority_blocker_transaction = 0;
    m_current_packet_wait_cycles = 0;
    m_current_collect_wait_cycles = 0;
    m_current_install_wait_cycles = 0;
    m_current_l1_publish_wait_cycles = 0;
    m_current_publish_wait_cycles = 0;
    m_current_release_wait_cycles = 0;
    m_commit_control_gap = CommitControlGap::None;
    m_commit_control_gap_start_tick = 0;
    m_current_control_gap_cycles = 0;
    m_current_data_source_waits = 0;
    m_current_commit_prepare_failures = 0;
    m_read_versions.clear();
    m_read_victim.clear();
    m_write_buffer.clear();
    m_write_lines.clear();
    m_prepared_commit_lines.clear();
    m_prepared_commit_versions.clear();
    m_ruby_system->tccTransactionStateChanged(m_version);
    validateTransactionState("clearTransaction");
}

void
TCCSequencer::tmAbort(
    bool conflict, bool outstanding, bool restart, bool deadline)
{
    if (!m_tm_active)
        return;
    fatal_if(m_io_serialized,
             "Cannot roll back TCC context %u after the I/O gate opened",
             m_version);
    fatal_if(m_write_through_active,
             "Cannot roll back TCC context %u after overflow write-through",
             m_version);
    fatal_if((conflict ? 1 : 0) + (restart ? 1 : 0) +
                 (deadline ? 1 : 0) > 1,
             "TCC context %u received multiple abort causes", m_version);
    fatal_if(m_commit_data_sent,
             "Cannot abort TCC context %u after commit-data collection began",
             m_version);
    const bool restartable_entry =
        conflict || outstanding || restart || deadline;
    if (restartable_entry &&
        (expireLogicalExecutionDeadline(false) ||
         expireLogicalTerminalPretokenDeadline(false))) {
        // At a same-tick terminal/deadline race, the elapsed execution budget
        // is authoritative.  Count one restartable deadline abort rather than
        // allowing a late restartable boundary to bypass the budget.  A plain
        // program-requested TMABORT is deliberately excluded: its caller
        // discards the checkpoint instead of scheduling a retry, so converting
        // it into a deadline abort here would violate the caller contract.
        conflict = false;
        outstanding = false;
        restart = false;
        deadline = true;
    } else {
        retireLogicalExecutionDeadline(false);
        retireLogicalTerminalPretokenDeadline(false);
    }
    const bool entered_commit = m_commit_waiting;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"ABORT\",\"core\":%u,\"tx\":%llu,"
            "\"reason\":\"%s\"}\n", m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            conflict ? "conflict" :
                (deadline ? "deadline" :
                    (restart ? "restart" : "explicit")));
    recordTerminalEvent();
    finishCommitServiceWait(false);
    finishCommitWait(false);
    finishExecutionPhase();
    const uint64_t aborted_cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_begin_tick));
    m_tcc_aborted_transaction_cycles += aborted_cycles;
    if (aborted_cycles > m_tcc_max_aborted_transaction_cycles.value())
        m_tcc_max_aborted_transaction_cycles = aborted_cycles;
    m_tcc_aborted_transaction_cycle_distribution.sample(aborted_cycles);
    ++m_tm_aborts;
    if (m_retry_bound_recovery_active) {
        ++m_tcc_retry_bound_recovery_aborts;
        if (m_retry_bound_recovery_token_acquired)
            ++m_tcc_retry_bound_recovery_post_acquire_aborts;
    }
    recordLogicalResponseAbort(
        conflict || deadline, entered_commit, conflict, outstanding,
        deadline);
    if (conflict || deadline)
        recordRestartableAbort(conflict, deadline);
    if (conflict || restart || deadline) {
        m_restart_timestamp = m_transaction_timestamp;
        m_restart_timestamp_valid = true;
        m_restart_pending = true;
        m_restart_ordered = m_ordered;
        m_restart_sequence = m_sequence;
        m_restart_phase = m_phase;
    }
    if (conflict) {
        recordConflictProgress();
        ++m_tm_conflict_aborts;
        ++m_consecutive_conflict_aborts;
        if (m_consecutive_conflict_aborts >
            m_tcc_max_consecutive_conflict_aborts.value()) {
            m_tcc_max_consecutive_conflict_aborts =
                m_consecutive_conflict_aborts;
        }

        uint64_t delay = 1;
        if (m_conflict_backoff_base_cycles) {
            delay = m_conflict_backoff_base_cycles;
            const uint64_t limit = m_conflict_backoff_max_cycles
                ? m_conflict_backoff_max_cycles : delay;
            for (uint64_t attempt = 1;
                 attempt < m_consecutive_conflict_aborts && delay < limit;
                 ++attempt) {
                if (delay > limit / 2) {
                    delay = limit;
                    break;
                }
                delay *= 2;
            }
            delay = std::min(delay, limit);
            if (m_conflict_backoff_core_skew_cycles) {
                const uint64_t skew = m_version %
                    (m_conflict_backoff_core_skew_cycles + 1);
                delay = std::min(delay + skew, limit);
            }
            ++m_tcc_conflict_backoff_events;
            m_tcc_conflict_backoff_cycles += delay;
        }
        m_restart_backoff_cycles = delay;
    } else if (deadline) {
        // A timing-policy abort is restartable, but it is not evidence of a
        // data conflict.  Preserve any earlier conflict-recovery history and
        // do not apply the exponential conflict backoff policy.
        ++m_tm_deadline_aborts;
        m_restart_backoff_cycles = 1;
    } else {
        finishRetryEpisode(false);
        if (m_conflict_progress_pending) {
            ++m_tcc_conflict_progress_censored_samples;
            m_conflict_progress_pending = false;
        }
        ++m_tm_explicit_aborts;
        m_consecutive_conflict_aborts = 0;
        m_restart_backoff_cycles = 1;
        if (restart) {
            ++m_tm_restart_requests;
        } else {
            m_restart_timestamp_valid = false;
            m_restart_pending = false;
        }
    }
    clearTransaction(false);
}

bool
TCCSequencer::tmConsumeRestartPending()
{
    bool pending = m_restart_pending;
    m_restart_pending = false;
    return pending;
}

void
TCCSequencer::tccRecordRestartScheduled()
{
    if (!m_logical_response_bound_check ||
        !m_logical_response_gap_pending) {
        return;
    }
    fatal_if(!m_logical_response_active || m_tm_active ||
                 m_logical_retry_gap_schedule_seen ||
                 curTick() < m_logical_response_last_abort_tick,
             "TCC context %u recorded an invalid restart schedule",
             m_version);
    m_logical_retry_gap_schedule_seen = true;
    m_logical_retry_gap_schedule_tick = curTick();
}

void
TCCSequencer::tccRecordRestartEventAttempt()
{
    if (!m_logical_response_bound_check ||
        !m_logical_response_gap_pending) {
        return;
    }
    if (m_logical_retry_gap_event_seen)
        return;
    fatal_if(!m_logical_retry_gap_schedule_seen || m_tm_active ||
                 curTick() < m_logical_retry_gap_schedule_tick,
             "TCC context %u observed an invalid first restart event",
             m_version);
    m_logical_retry_gap_event_seen = true;
    m_logical_retry_gap_event_tick = curTick();
}

void
TCCSequencer::tccRecordRestartSuspendBlocked(unsigned wait_class)
{
    if (!m_logical_response_bound_check ||
        !m_logical_response_gap_pending) {
        return;
    }
    fatal_if(wait_class >= NumRestartSuspendWaitClasses ||
                 !m_logical_retry_gap_event_seen ||
                 m_logical_retry_gap_ready_seen || m_tm_active ||
                 curTick() < m_logical_retry_gap_event_tick,
             "TCC context %u recorded invalid CPU suspend blocker %u",
             m_version, wait_class);
    if (m_logical_retry_gap_suspend_wait_open) {
        fatal_if(curTick() < m_logical_retry_gap_suspend_wait_start_tick,
                 "TCC context %u CPU suspend sample moved backward",
                 m_version);
        m_logical_retry_gap_suspend_wait_ticks[
            m_logical_retry_gap_suspend_wait_class] +=
                curTick() - m_logical_retry_gap_suspend_wait_start_tick;
    }
    m_logical_retry_gap_suspend_wait_open = true;
    m_logical_retry_gap_suspend_wait_class = wait_class;
    m_logical_retry_gap_suspend_wait_start_tick = curTick();
}

void
TCCSequencer::tccRecordRestartReady()
{
    if (!m_logical_response_bound_check ||
        !m_logical_response_gap_pending) {
        return;
    }
    if (m_logical_retry_gap_ready_seen)
        return;
    fatal_if(!m_logical_retry_gap_event_seen || m_tm_active ||
                 curTick() < m_logical_retry_gap_event_tick,
             "TCC context %u recorded invalid CPU restart readiness",
             m_version);
    if (m_logical_retry_gap_suspend_wait_open) {
        fatal_if(curTick() < m_logical_retry_gap_suspend_wait_start_tick,
                 "TCC context %u CPU suspend readiness moved backward",
                 m_version);
        m_logical_retry_gap_suspend_wait_ticks[
            m_logical_retry_gap_suspend_wait_class] +=
                curTick() - m_logical_retry_gap_suspend_wait_start_tick;
        m_logical_retry_gap_suspend_wait_open = false;
        m_logical_retry_gap_suspend_wait_start_tick = 0;
    }
    m_logical_retry_gap_ready_seen = true;
    m_logical_retry_gap_ready_tick = curTick();
}

Cycles
TCCSequencer::tmRestartBackoffCycles()
{
    uint64_t effective = m_restart_backoff_cycles;
    const bool bounded_gap = m_enforce_logical_retry_gap_deadline &&
        m_logical_response_gap_pending;
    fatal_if(bounded_gap &&
                 (m_logical_retry_gap_deadline_armed ? 1 : 0) +
                     (m_logical_retry_gap_deadline_missed ? 1 : 0) != 1,
             "TCC context %u scheduled a bounded restart without exactly "
             "one armed-or-missed retry-gap deadline", m_version);
    const uint64_t effective_bound = m_logical_retry_gap_deadline_missed
        ? 0 : m_bound_logical_retry_gap_cycles;
    if (bounded_gap && effective > effective_bound) {
        effective = effective_bound;
        ++m_tcc_logical_retry_gap_backoff_clamps;
    }
    if (bounded_gap && m_logical_retry_gap_deadline_armed &&
        m_test_retry_gap_extra_delay_cycles) {
        effective = checkedBoundAdd(
            effective, m_test_retry_gap_extra_delay_cycles,
            "verification retry-gap extra delay");
        ++m_tcc_test_retry_gap_delay_activations;
    }
    return Cycles(effective);
}

bool
TCCSequencer::tmRestart()
{
    if (m_tm_active)
        return false;
    bool ordered = m_restart_ordered;
    uint64_t sequence = m_restart_sequence;
    uint64_t phase = m_restart_phase;
    const bool preserve_timestamp = m_restart_timestamp_valid;
    const uint64_t timestamp = m_restart_timestamp;
    m_restart_ordered = false;
    m_restart_timestamp_valid = false;
    const bool started =
        ordered ? tmBeginOrdered(sequence, phase) : tmBegin();
    if (!started) {
        m_restart_timestamp_valid = preserve_timestamp;
        return false;
    }
    if (preserve_timestamp)
        m_transaction_timestamp = timestamp;
    return true;
}

void
TCCSequencer::tccRecordCommitSuspend()
{
    ++m_tcc_commit_suspends;
}

void
TCCSequencer::tccRecordEventCommitCompletion()
{
    ++m_tcc_event_commit_completions;
}

void
TCCSequencer::tccNotifyCommitReady()
{
    if (m_event_driven_commit && m_commit_waiting &&
        pseudo_inst::notifyTmCommitReady(m_version)) {
        ++m_tcc_commit_wakeups;
    }
}

void
TCCSequencer::tccRecordFifoEnqueue(
    uint64_t requests_ahead, Tick enqueue_tick, Tick grant_ready_tick,
    bool idle_head_admission)
{
    fatal_if(m_fifo_queue_active || m_fifo_admission_valid,
             "TCC context %u was admitted to the FIFO twice", m_version);
    fatal_if(grant_ready_tick <= enqueue_tick,
             "TCC FIFO grant must be registered after request sampling");
    m_fifo_queue_active = true;
    m_fifo_admission_valid = true;
    m_fifo_idle_head_admission = idle_head_admission;
    m_fifo_enqueue_tick = enqueue_tick;
    m_fifo_grant_ready_tick = grant_ready_tick;
    m_fifo_admission_tick = enqueue_tick;
    m_fifo_requests_ahead = requests_ahead;
    if (m_enforce_idle_head_to_grant_deadline && idle_head_admission &&
        tccFifoRuntimeDeadlineEligible())
        armFifoIdleHeadDeadline();
    ++m_tcc_fifo_enqueues;
    m_tcc_fifo_requests_ahead += requests_ahead;
    if (requests_ahead > m_tcc_fifo_max_requests_ahead.value())
        m_tcc_fifo_max_requests_ahead = requests_ahead;
    DPRINTF(RubySequencer,
            "TCC_FIFO event=enqueue core=%u tx=%llu tick=%llu "
            "ready=%llu ahead=%llu idle_head=%u\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(enqueue_tick),
            static_cast<unsigned long long>(grant_ready_tick),
            static_cast<unsigned long long>(requests_ahead),
            idle_head_admission);
}

void
TCCSequencer::tccRecordFifoShiftedBack()
{
    fatal_if(!m_fifo_queue_active,
             "TCC context %u shifted in FIFO without an active request",
             m_version);
    fatal_if(m_fifo_enqueue_tick != curTick(),
             "TCC FIFO insertion reordered requests from different ticks");
    if (m_fifo_idle_head_deadline_armed) {
        ++m_tcc_idle_head_deadline_demotions;
        disarmFifoIdleHeadDeadline();
    }
    if (m_fifo_handoff_deadline_armed) {
        ++m_tcc_fifo_handoff_deadline_demotions;
        disarmFifoHandoffDeadline();
    }
    m_fifo_idle_head_admission = false;
    ++m_fifo_requests_ahead;
    ++m_tcc_fifo_requests_ahead;
    ++m_tcc_fifo_same_tick_reorders;
    if (m_fifo_requests_ahead > m_tcc_fifo_max_requests_ahead.value())
        m_tcc_fifo_max_requests_ahead = m_fifo_requests_ahead;
}

void
TCCSequencer::tccRecordFifoGrant(
    Tick enqueue_tick, Tick grant_ready_tick, bool idle_head_admission)
{
    fatal_if(!m_fifo_queue_active || enqueue_tick != m_fifo_enqueue_tick ||
             grant_ready_tick != m_fifo_grant_ready_tick,
             "TCC FIFO grant metadata mismatch for context %u", m_version);
    fatal_if(idle_head_admission != m_fifo_idle_head_admission,
             "TCC FIFO idle-head metadata mismatch for context %u",
             m_version);
    fatal_if(curTick() < grant_ready_tick,
             "TCC FIFO granted context %u in its request-sampling cycle",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - enqueue_tick));
    ++m_tcc_fifo_grants;
    m_tcc_fifo_queue_wait_cycles += cycles;
    if (cycles > m_tcc_fifo_max_queue_wait_cycles.value())
        m_tcc_fifo_max_queue_wait_cycles = cycles;
    m_tcc_fifo_requests_ahead_distribution.sample(m_fifo_requests_ahead);
    m_tcc_fifo_queue_wait_cycle_distribution.sample(cycles);
    if (idle_head_admission) {
        m_tcc_fifo_idle_head_to_grant_cycles += cycles;
        if (cycles >
            m_tcc_fifo_max_idle_head_to_grant_cycles.value()) {
            m_tcc_fifo_max_idle_head_to_grant_cycles = cycles;
        }
        ++m_tcc_fifo_idle_head_to_grant_samples;
        if (m_fifo_end_to_end_bound_check) {
            m_tcc_configured_idle_head_to_grant_bound_cycles =
                m_bound_idle_head_to_grant_cycles;
            ++m_tcc_idle_head_to_grant_bound_checks;
            if (cycles >
                m_tcc_max_checked_idle_head_to_grant_cycles.value()) {
                m_tcc_max_checked_idle_head_to_grant_cycles = cycles;
            }
            if (cycles > m_bound_idle_head_to_grant_cycles) {
                ++m_tcc_idle_head_to_grant_bound_violations;
                warn("TCC context %u transaction %llu idle-head "
                     "admission-to-grant latency %llu cycles exceeds "
                     "configured A_bound %u cycles",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(cycles),
                     m_bound_idle_head_to_grant_cycles);
            }
        }
        if (m_enforce_idle_head_to_grant_deadline &&
            tccFifoRuntimeDeadlineEligible()) {
            fatal_if(!m_fifo_idle_head_deadline_armed,
                     "TCC context %u granted an idle-head request without "
                     "an armed deadline", m_version);
            fatal_if(cycles > m_bound_idle_head_to_grant_cycles,
                     "TCC context %u granted transaction %llu after the "
                     "idle-head A deadline (%llu > %u cycles)",
                     m_version,
                     static_cast<unsigned long long>(m_transaction_serial),
                     static_cast<unsigned long long>(cycles),
                     m_bound_idle_head_to_grant_cycles);
            ++m_tcc_idle_head_deadline_met_grants;
            disarmFifoIdleHeadDeadline();
        }
    }
    DPRINTF(RubySequencer,
            "TCC_FIFO event=grant core=%u tx=%llu tick=%llu wait=%llu "
            "ahead=%llu idle_head=%u\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(curTick()),
            static_cast<unsigned long long>(cycles),
            static_cast<unsigned long long>(m_fifo_requests_ahead),
            idle_head_admission);
    m_fifo_queue_active = false;
    m_fifo_idle_head_admission = false;
    m_fifo_enqueue_tick = 0;
    m_fifo_grant_ready_tick = 0;
    m_fifo_requests_ahead = 0;
}

void
TCCSequencer::disarmFifoHandoffDeadline()
{
    if (!m_fifo_handoff_deadline_armed)
        return;
    m_fifo_handoff_deadline_armed = false;
    m_fifo_handoff_from_token_release = false;
    m_fifo_handoff_deadline_start_tick = 0;
}

void
TCCSequencer::tccRecordFifoHandoffStart(
    Tick start_tick, bool token_release)
{
    fatal_if(!m_fifo_queue_active || start_tick > curTick() ||
                 m_commit_token_acquired || m_commit_data_sent ||
                 m_fifo_idle_head_deadline_armed ||
                 m_fifo_handoff_deadline_armed,
             "TCC context %u received an invalid FIFO handoff start",
             m_version);
    if (!m_enforce_release_to_grant_deadline ||
        !tccFifoRuntimeDeadlineEligible()) {
        return;
    }
    m_fifo_handoff_deadline_armed = true;
    m_fifo_handoff_from_token_release = token_release;
    if (!token_release)
        m_fifo_head_transfer_seen = true;
    m_fifo_handoff_deadline_start_tick = start_tick;
    ++m_tcc_fifo_handoff_deadline_arms;
    if (!token_release)
        ++m_tcc_fifo_handoff_deadline_head_transfer_arms;
    m_tcc_configured_release_to_grant_bound_cycles =
        m_bound_release_to_grant_cycles;
    DPRINTF(RubySequencer,
            "TCC_FIFO event=handoff_deadline_arm core=%u tx=%llu "
            "start=%llu bound=%u origin=%s\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(start_tick),
            m_bound_release_to_grant_cycles,
            token_release ? "token_release" : "head_transfer");
}

void
TCCSequencer::tccAbortFifoHandoffDeadline(
    Tick start_tick, bool asynchronous)
{
    fatal_if(!m_fifo_handoff_deadline_armed ||
                 !m_enforce_release_to_grant_deadline ||
                 !tccFifoRuntimeDeadlineEligible() ||
                 start_tick != m_fifo_handoff_deadline_start_tick ||
                 !m_fifo_queue_active || m_commit_token_acquired ||
                 m_commit_data_sent || m_commit_publish_sent ||
                 m_commit_release_sent,
             "TCC context %u received an invalid FIFO handoff deadline",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - start_tick));
    fatal_if(cycles <= m_bound_release_to_grant_cycles,
             "TCC context %u FIFO handoff deadline fired before G+1",
             m_version);
    const bool token_release = m_fifo_handoff_from_token_release;
    disarmFifoHandoffDeadline();
    ++m_tcc_fifo_handoff_deadline_aborts;
    if (asynchronous)
        ++m_tcc_fifo_handoff_deadline_event_aborts;
    else
        ++m_tcc_fifo_handoff_deadline_synchronous_aborts;
    if (cycles > m_tcc_max_fifo_handoff_deadline_abort_cycles.value())
        m_tcc_max_fifo_handoff_deadline_abort_cycles = cycles;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"FIFO_HANDOFF_DEADLINE_ABORT\","
            "\"core\":%u,\"tx\":%llu,\"elapsed\":%llu,\"bound\":%u,"
            "\"origin\":\"%s\",\"source\":\"%s\"}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(cycles),
            m_bound_release_to_grant_cycles,
            token_release ? "token_release" : "head_transfer",
            asynchronous ? "event" : "pre_grant");
    tmAbort(false, false, false, true);
    if (asynchronous)
        pseudo_inst::scheduleTmConflictRestart(m_version, false);
}

void
TCCSequencer::tccRecordFifoHandoffDeadlineStaleEvent()
{
    ++m_tcc_fifo_handoff_deadline_stale_events;
}

void
TCCSequencer::tccRecordFifoHandoffTestDelayActivation()
{
    ++m_tcc_fifo_handoff_test_delay_activations;
}

void
TCCSequencer::recordFifoHandoffGrant(
    Tick start_tick, bool token_release)
{
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - start_tick));
    if (m_fifo_wcl_bound_check) {
        m_tcc_configured_release_to_grant_bound_cycles =
            m_bound_release_to_grant_cycles;
        ++m_tcc_fifo_handoff_bound_checks;
        if (cycles > m_tcc_max_checked_fifo_handoff_cycles.value())
            m_tcc_max_checked_fifo_handoff_cycles = cycles;
        if (cycles > m_bound_release_to_grant_cycles) {
            ++m_tcc_fifo_handoff_bound_violations;
            warn("TCC context %u transaction %llu FIFO %s-to-grant "
                 "segment %llu cycles exceeds configured G_bound %u",
                 m_version,
                 static_cast<unsigned long long>(m_transaction_serial),
                 token_release ? "release" : "head-transfer",
                 static_cast<unsigned long long>(cycles),
                 m_bound_release_to_grant_cycles);
        }
    }
    if (!m_enforce_release_to_grant_deadline ||
        !tccFifoRuntimeDeadlineEligible()) {
        fatal_if(m_fifo_handoff_deadline_armed,
                 "TCC context %u retained an ineligible handoff deadline",
                 m_version);
        return;
    }
    fatal_if(!m_fifo_handoff_deadline_armed ||
                 start_tick != m_fifo_handoff_deadline_start_tick ||
                 token_release != m_fifo_handoff_from_token_release,
             "TCC context %u FIFO handoff grant metadata mismatch",
             m_version);
    fatal_if(cycles > m_bound_release_to_grant_cycles,
             "TCC context %u granted transaction %llu after the FIFO G "
             "deadline (%llu > %u cycles)",
             m_version,
             static_cast<unsigned long long>(m_transaction_serial),
             static_cast<unsigned long long>(cycles),
             m_bound_release_to_grant_cycles);
    ++m_tcc_fifo_handoff_deadline_met_grants;
    disarmFifoHandoffDeadline();
}

void
TCCSequencer::tccRecordFifoReleaseToGrant(Tick release_tick)
{
    fatal_if(!m_fifo_queue_active,
             "TCC context %u received a FIFO service-gap sample without "
             "an active request", m_version);
    fatal_if(release_tick > curTick(),
             "TCC context %u received a future FIFO release tick", m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - release_tick));
    recordFifoHandoffGrant(release_tick, true);
    m_tcc_fifo_release_to_grant_cycles += cycles;
    if (cycles > m_tcc_fifo_max_release_to_grant_cycles.value())
        m_tcc_fifo_max_release_to_grant_cycles = cycles;
    ++m_tcc_fifo_release_to_grant_samples;
    m_tcc_fifo_release_to_grant_distribution.sample(cycles);
    if (m_fifo_wcl_bound_check) {
        m_tcc_configured_release_to_grant_bound_cycles =
            m_bound_release_to_grant_cycles;
        ++m_tcc_release_to_grant_bound_checks;
        if (cycles > m_tcc_max_checked_release_to_grant_cycles.value())
            m_tcc_max_checked_release_to_grant_cycles = cycles;
        if (cycles > m_bound_release_to_grant_cycles) {
            ++m_tcc_release_to_grant_bound_violations;
            warn("TCC context %u transaction %llu release-to-grant gap "
                 "%llu cycles exceeds configured G_bound %u cycles",
                 m_version,
                 static_cast<unsigned long long>(m_transaction_serial),
                 static_cast<unsigned long long>(cycles),
                 m_bound_release_to_grant_cycles);
        }
    }
    DPRINTF(RubySequencer,
            "TCC_FIFO event=service_gap core=%u tx=%llu release=%llu "
            "grant=%llu gap_cycles=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(release_tick),
            static_cast<unsigned long long>(curTick()),
            static_cast<unsigned long long>(cycles));
}

void
TCCSequencer::tccRecordFifoHeadTransferToGrant(Tick transfer_tick)
{
    fatal_if(!m_fifo_queue_active || transfer_tick > curTick(),
             "TCC context %u received invalid head-transfer metadata",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - transfer_tick));
    recordFifoHandoffGrant(transfer_tick, false);
    m_tcc_fifo_head_transfer_to_grant_cycles += cycles;
    if (cycles > m_tcc_fifo_max_head_transfer_to_grant_cycles.value())
        m_tcc_fifo_max_head_transfer_to_grant_cycles = cycles;
    ++m_tcc_fifo_head_transfer_to_grant_samples;
    DPRINTF(RubySequencer,
            "TCC_FIFO event=head_transfer_gap core=%u tx=%llu "
            "transfer=%llu grant=%llu gap_cycles=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(transfer_tick),
            static_cast<unsigned long long>(curTick()),
            static_cast<unsigned long long>(cycles));
}

void
TCCSequencer::tccRecordFifoCancel()
{
    fatal_if(!m_fifo_queue_active,
             "TCC context %u cancelled an inactive FIFO request", m_version);
    ++m_tcc_fifo_cancellations;
    m_tcc_fifo_requests_ahead_distribution.sample(m_fifo_requests_ahead);
    DPRINTF(RubySequencer,
            "TCC_FIFO event=cancel core=%u tx=%llu tick=%llu ahead=%llu\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(curTick()),
            static_cast<unsigned long long>(m_fifo_requests_ahead));
    if (m_fifo_idle_head_deadline_armed) {
        ++m_tcc_idle_head_deadline_cancellations;
        disarmFifoIdleHeadDeadline();
    }
    if (m_fifo_handoff_deadline_armed) {
        ++m_tcc_fifo_handoff_deadline_cancellations;
        disarmFifoHandoffDeadline();
    }
    m_fifo_queue_active = false;
    m_fifo_idle_head_admission = false;
    m_fifo_enqueue_tick = 0;
    m_fifo_grant_ready_tick = 0;
    m_fifo_requests_ahead = 0;
}

bool
TCCSequencer::recordCommitPrepareFailure(const char *reason)
{
    fatal_if(!m_tm_active || !m_commit_waiting || m_commit_data_sent,
             "TCC context %u recorded commit-prepare failure in an invalid "
             "state", m_version);
    ++m_current_commit_prepare_failures;
    ++m_tcc_commit_prepare_failures;
    if (m_current_commit_prepare_failures >
        m_tcc_max_commit_prepare_failures_per_transaction.value()) {
        m_tcc_max_commit_prepare_failures_per_transaction =
            m_current_commit_prepare_failures;
    }
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"PREP_RETRY\",\"core\":%u,"
            "\"tx\":%llu,\"reason\":\"%s\",\"failure\":%llu,"
            "\"bounded\":%s,\"budget\":%u}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial), reason,
            static_cast<unsigned long long>(
                m_current_commit_prepare_failures),
            m_bounded_commit_prepare ? "true" : "false",
            m_commit_prepare_retry_budget);

    if (!m_bounded_commit_prepare ||
        m_current_commit_prepare_failures <=
            m_commit_prepare_retry_budget) {
        return true;
    }

    ++m_tcc_commit_prepare_budget_aborts;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"PREP_BUDGET_ABORT\","
            "\"core\":%u,\"tx\":%llu,\"reason\":\"%s\","
            "\"failure\":%llu,\"budget\":%u}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial), reason,
            static_cast<unsigned long long>(
                m_current_commit_prepare_failures),
            m_commit_prepare_retry_budget);
    tmAbort(true);
    return false;
}

bool
TCCSequencer::prepareCommitData()
{
    fatal_if(!m_tm_active || !m_commit_waiting || m_commit_data_sent,
             "TCC context %u prepared commit data in an invalid state",
             m_version);
    // The directory keeps one TBE per collected line until release.  Without
    // this preflight a larger serialized-overflow transaction fills the TBE
    // table, then waits forever for a collect acknowledgement that cannot be
    // produced.  Reject an unsupported footprint before any commit data leaks.
    fatal_if(m_write_lines.size() > m_commit_line_capacity,
             "TCC context %u commit has %llu write-set lines, exceeding "
             "configured directory collect capacity %u; increase "
             "--tcc-directory-tbes or bound this transaction's write set",
             m_version,
             static_cast<unsigned long long>(m_write_lines.size()),
             m_commit_line_capacity);
    m_commit_prepare_waiting_for_owner = false;

    const uint64_t block_size = m_ruby_system->getBlockSizeBytes();
    const uint64_t packet_bytes =
        m_write_lines.size() * (block_size + sizeof(Addr));

    bool snapshot_valid = m_commit_data_prepared &&
        m_prepared_packet_bytes == packet_bytes &&
        m_prepared_commit_lines.size() == m_write_lines.size();
    if (snapshot_valid) {
        for (Addr line : m_write_lines) {
            if (!m_prepared_commit_lines.count(line)) {
                snapshot_valid = false;
                break;
            }
        }
    }
    if (snapshot_valid) {
        for (const auto &[line, version] : m_prepared_commit_versions) {
            if (m_ruby_system->tccVersion(line) != version) {
                snapshot_valid = false;
                break;
            }
        }
    }
    if (snapshot_valid)
        return true;

    if (m_commit_data_prepared) {
        ++m_tcc_commit_data_reprepares;
        if (!recordCommitPrepareFailure("stale_snapshot"))
            return false;
        if (m_commit_token_acquired && !m_overflow_serialized &&
            !m_retry_bound_recovery_token_acquired) {
            // A non-transactional writer can invalidate a partial-line
            // baseline while this transaction owns the token but is still
            // waiting to send commit data.  No data has escaped yet, so this
            // is a recoverable conflict rather than a simulator failure.
            tmAbort(true);
            return false;
        }
        if (!m_commit_token_acquired) {
            // A strict-FIFO requester owns a queue position before snapshot
            // preparation.  Rebuilding a stale private snapshot must not
            // silently move it to the tail; an architectural abort will use
            // clearTransaction() to cancel the request explicitly.
            if (!m_ruby_system->tccFairCommitArbiter() ||
                !m_ruby_system->tccCommitQueued(m_version)) {
                m_ruby_system->tccCancelCommit(m_version);
                finishTokenWait();
            }
        }
        finishCommitServiceWait(false);
        m_commit_data_prepared = false;
        m_prepared_commit_sequence = 0;
        m_prepared_packet_bytes = 0;
        m_prepared_commit_lines.clear();
        m_prepared_commit_versions.clear();
    }

    if (!m_ruby_system->tccCommitDataStable(m_version)) {
        ++m_tcc_commit_prepare_owner_busy_waits;
        if (!recordCommitPrepareFailure("owner_busy"))
            return false;
        m_commit_prepare_waiting_for_owner = true;
        return false;
    }

    const uint64_t sequence_before = m_ruby_system->tccCommitSequence();
    std::map<Addr, DataBlock> prepared_lines;
    std::map<Addr, uint64_t> prepared_versions;
    for (Addr line : m_write_lines) {
        DataBlock data(block_size);
        uint64_t baseline_version = 0;
        bool uses_baseline = false;
        if (!buildCommitLine(
                line, data, baseline_version, uses_baseline)) {
            ++m_tcc_commit_prepare_line_source_waits;
            if (!recordCommitPrepareFailure("line_source"))
                return false;
            return false;
        }
        prepared_lines.emplace(line, data);
        if (uses_baseline)
            prepared_versions.emplace(line, baseline_version);
    }

    if (!m_ruby_system->tccCommitDataStable(m_version) ||
        m_ruby_system->tccCommitSequence() != sequence_before) {
        ++m_tcc_commit_prepare_snapshot_races;
        if (!recordCommitPrepareFailure("global_snapshot_race"))
            return false;
        return false;
    }
    for (const auto &[line, version] : prepared_versions) {
        if (m_ruby_system->tccVersion(line) != version) {
            ++m_tcc_commit_prepare_snapshot_races;
            if (!recordCommitPrepareFailure("line_snapshot_race"))
                return false;
            return false;
        }
    }

    m_prepared_commit_lines.swap(prepared_lines);
    m_prepared_commit_versions.swap(prepared_versions);
    m_prepared_commit_sequence = sequence_before;
    m_prepared_packet_bytes = packet_bytes;
    m_commit_data_prepared = true;
    m_commit_data_source_retry_scheduled = false;
    m_commit_data_source_retry_serial = 0;
    m_commit_prepare_waiting_for_owner = false;
    finishCommitDataPrepareWait();
    validateTransactionState("prepareCommitData");
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"PREP_READY\",\"core\":%u,"
            "\"tx\":%llu,\"sequence\":%llu,\"lines\":%llu,"
            "\"bytes\":%llu}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(m_prepared_commit_sequence),
            static_cast<unsigned long long>(m_prepared_commit_lines.size()),
            static_cast<unsigned long long>(m_prepared_packet_bytes));
    return true;
}

bool
TCCSequencer::buildCommitLine(
    Addr line, DataBlock &data, uint64_t &baseline_version,
    bool &uses_baseline) const
{
    const unsigned block_size = m_ruby_system->getBlockSizeBytes();
    std::vector<uint8_t> bytes(block_size);
    bool fully_buffered = true;
    for (unsigned i = 0; i < block_size; ++i) {
        auto it = m_write_buffer.find(line + i);
        if (it == m_write_buffer.end()) {
            fully_buffered = false;
            break;
        }
        bytes[i] = it->second;
    }

    uses_baseline = !fully_buffered;
    baseline_version = 0;
    if (!fully_buffered) {
        const uint64_t version_before = m_ruby_system->tccVersion(line);
        auto req = std::make_shared<Request>(
            line, block_size, 0, m_controller->getRequestorId());
        Packet pkt(req, MemCmd::ReadReq);
        pkt.dataStatic(bytes.data());
        if (!m_ruby_system->functionalRead(&pkt))
            return false;
        const uint64_t version_after = m_ruby_system->tccVersion(line);
        if (version_before != version_after)
            return false;
        baseline_version = version_after;
    }

    auto it = m_write_buffer.lower_bound(line);
    while (it != m_write_buffer.end() && it->first < line + block_size) {
        bytes[it->first - line] = it->second;
        ++it;
    }

    data.setData(bytes.data(), 0, block_size);
    return true;
}

void
TCCSequencer::injectCommitData(
    Addr line, uint64_t order, const DataBlock &data)
{
    m_controller->tccInjectCommitData(
        line, m_version, order, data,
        static_cast<int>(m_ruby_system->getBlockSizeBytes()));
}

void
TCCSequencer::injectCommitLine(
    Addr line, uint64_t order, const NetDest &destinations)
{
    m_controller->tccInjectCommit(
        line, m_version, order, destinations);
}

void
TCCSequencer::injectCommitRelease(Addr line, uint64_t order)
{
    m_controller->tccInjectCommitRelease(line, m_version, order);
}

void
TCCSequencer::finishCommitInstallWait()
{
    fatal_if(!m_commit_install_wait_active ||
                 m_commit_install_acks_pending,
             "Invalid TCC install-wait completion on context %u", m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_publish_wait_start_tick));
    m_tcc_commit_install_wait_cycles += cycles;
    if (cycles > m_tcc_max_commit_install_wait_cycles.value())
        m_tcc_max_commit_install_wait_cycles = cycles;
    ++m_tcc_commit_install_wait_transactions;
    m_current_install_wait_cycles = cycles;
    m_commit_install_completion_tick = curTick();
    m_commit_install_wait_active = false;
}

void
TCCSequencer::finishCommitL1PublishWait()
{
    fatal_if(!m_commit_l1_publish_wait_active ||
                 m_commit_publish_acks_pending,
             "Invalid TCC L1-publish completion on context %u",
             m_version);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_publish_wait_start_tick));
    m_tcc_commit_l1_publish_wait_cycles += cycles;
    if (cycles > m_tcc_max_commit_l1_publish_wait_cycles.value())
        m_tcc_max_commit_l1_publish_wait_cycles = cycles;
    ++m_tcc_commit_l1_publish_wait_transactions;
    m_current_l1_publish_wait_cycles = cycles;
    m_commit_l1_publish_completion_tick = curTick();
    m_commit_l1_publish_wait_active = false;
}

void
TCCSequencer::finishCommitPublishPhase()
{
    if (m_commit_install_acks_pending || m_commit_publish_acks_pending)
        return;
    fatal_if(m_commit_install_wait_active ||
                 m_commit_l1_publish_wait_active,
             "TCC publish phase completed with an active sub-path timer on "
             "context %u", m_version);
    retireProtectedServicePhase(ProtectedServicePhase::Publish);
    const uint64_t cycles = static_cast<uint64_t>(
        ticksToCycles(curTick() - m_commit_publish_wait_start_tick));
    m_tcc_commit_publish_wait_cycles += cycles;
    if (cycles > m_tcc_max_commit_publish_wait_cycles.value())
        m_tcc_max_commit_publish_wait_cycles = cycles;
    m_tcc_commit_publish_wait_distribution.sample(cycles);
    m_current_publish_wait_cycles = cycles;
    if (m_commit_install_completion_tick >
        m_commit_l1_publish_completion_tick) {
        ++m_tcc_publish_install_tail_transactions;
    } else if (m_commit_l1_publish_completion_tick >
               m_commit_install_completion_tick) {
        ++m_tcc_publish_l1_tail_transactions;
    } else {
        ++m_tcc_publish_tied_tail_transactions;
    }
    m_commit_publish_wait_start_tick = 0;
    startCommitControlGap(CommitControlGap::PublishToRelease);
    tccNotifyCommitReady();
}

void
TCCSequencer::tccObserveOverflowWriteAck(Addr line, uint64_t serial)
{
    fatal_if(!m_tm_active || !m_write_through_active ||
                 !m_overflow_segment_inflight || !m_overflow_packet ||
                 m_overflow_segment_index >= m_overflow_segments.size() ||
                 serial != m_transaction_serial ||
                 line != m_overflow_segments[m_overflow_segment_index].line,
             "Invalid TCC overflow memory acknowledgement on context %u",
             m_version);
    const auto &segment = m_overflow_segments[m_overflow_segment_index];
    // RubyPort serves SE-mode CPU reads from PhysMem when
    // access_backing_store is enabled. The directory's timing memory write
    // has already completed; only now mirror the acknowledged bytes into
    // that CPU-visible backing store. This must not be the timing/protocol
    // write path, and the stalled CPU packet is not retried before the ACK.
    fatal_if(!m_ruby_system->getPhysMem(),
             "TCC overflow has no physical backing memory");
    auto backing_req = std::make_shared<Request>(
        segment.line + segment.offset, segment.bytes.size(), 0,
        m_controller->getRequestorId());
    Packet backing_pkt(backing_req, MemCmd::WriteReq);
    backing_pkt.dataStatic(const_cast<uint8_t*>(segment.bytes.data()));
    m_ruby_system->getPhysMem()->functionalAccess(&backing_pkt);
    m_tcc_write_through_bytes += segment.bytes.size();
    ++m_tcc_write_through_acks;
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"OVERFLOW_WRITE_ACK\","
            "\"core\":%u,\"tx\":%llu,\"line\":%llu,"
            "\"bytes\":%llu}\n",
            m_version, static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(line),
            static_cast<unsigned long long>(segment.bytes.size()));
    // The old clean L1 copy cannot satisfy this core's subsequent reads:
    // the Directory has just installed the transaction's newer bytes.
    if (m_dcache->isTagPresent(line))
        m_dcache->deallocate(line);
    if (m_icache != m_dcache && m_icache->isTagPresent(line))
        m_icache->deallocate(line);
    m_overflow_segment_inflight = false;
    ++m_overflow_segment_index;
    if (m_overflow_segment_index < m_overflow_segments.size()) {
        injectNextOverflowWrite();
    } else {
        m_overflow_packet_ready = true;
        trySendRetries();
    }
}

void
TCCSequencer::tccObserveCommitDataAck(Addr line, uint64_t order)
{
    fatal_if(!m_tm_active || !m_commit_token_acquired ||
             !m_commit_data_sent || !m_commit_data_acks_pending ||
             order != m_commit_data_order,
             "Invalid TCC collect acknowledgement on context %u", m_version);
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"COMMIT_COLLECT_ACK\",\"core\":%u,"
            "\"tx\":%llu,\"order\":%llu,\"line\":%llu}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(order),
            static_cast<unsigned long long>(line));
    --m_commit_data_acks_pending;
    ++m_tcc_commit_data_acks;
    if (!m_commit_data_acks_pending) {
        retireProtectedServicePhase(ProtectedServicePhase::Collect);
        const uint64_t cycles = static_cast<uint64_t>(
            ticksToCycles(curTick() - m_commit_data_wait_start_tick));
        m_tcc_commit_data_wait_cycles += cycles;
        if (cycles > m_tcc_max_commit_data_wait_cycles.value())
            m_tcc_max_commit_data_wait_cycles = cycles;
        m_tcc_commit_data_wait_distribution.sample(cycles);
        m_current_collect_wait_cycles = cycles;
        m_commit_data_wait_start_tick = 0;
        startCommitControlGap(CommitControlGap::CollectToPublish);
        tccNotifyCommitReady();
    }
}

void
TCCSequencer::tccObserveCommitInstallAck(Addr line, uint64_t order)
{
    fatal_if(!m_tm_active || !m_commit_publish_sent ||
             !m_commit_install_acks_pending || order != m_commit_data_order,
             "Invalid TCC install acknowledgement on context %u", m_version);
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"COMMIT_INSTALL_ACK\",\"core\":%u,"
            "\"tx\":%llu,\"order\":%llu,\"line\":%llu}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(order),
            static_cast<unsigned long long>(line));
    --m_commit_install_acks_pending;
    ++m_tcc_commit_install_acks;
    if (!m_commit_install_acks_pending) {
        finishCommitInstallWait();
        finishCommitPublishPhase();
    }
}

void
TCCSequencer::tccObserveCommitPublishAck(Addr line, uint64_t order)
{
    fatal_if(!m_tm_active || !m_commit_publish_sent ||
             !m_commit_publish_acks_pending || order != m_commit_data_order,
             "Invalid TCC publish acknowledgement on context %u", m_version);
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"COMMIT_PUBLISH_ACK\",\"core\":%u,"
            "\"tx\":%llu,\"order\":%llu,\"line\":%llu}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(order),
            static_cast<unsigned long long>(line));
    --m_commit_publish_acks_pending;
    ++m_tcc_commit_publish_acks;
    if (!m_commit_publish_acks_pending) {
        finishCommitL1PublishWait();
        finishCommitPublishPhase();
    }
}

void
TCCSequencer::tccObserveCommitReleaseAck(Addr line, uint64_t order)
{
    fatal_if(!m_tm_active || !m_commit_release_sent ||
             !m_commit_release_acks_pending || order != m_commit_data_order,
             "Invalid TCC release acknowledgement on context %u", m_version);
    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"COMMIT_RELEASE_ACK\",\"core\":%u,"
            "\"tx\":%llu,\"order\":%llu,\"line\":%llu}\n",
            m_version,
            static_cast<unsigned long long>(m_transaction_serial),
            static_cast<unsigned long long>(order),
            static_cast<unsigned long long>(line));
    --m_commit_release_acks_pending;
    ++m_tcc_commit_release_acks;
    if (!m_commit_release_acks_pending) {
        retireProtectedServicePhase(ProtectedServicePhase::Release);
        const uint64_t cycles = static_cast<uint64_t>(
            ticksToCycles(curTick() - m_commit_release_wait_start_tick));
        m_tcc_commit_release_wait_cycles += cycles;
        if (cycles > m_tcc_max_commit_release_wait_cycles.value())
            m_tcc_max_commit_release_wait_cycles = cycles;
        m_tcc_commit_release_wait_distribution.sample(cycles);
        m_current_release_wait_cycles = cycles;
        m_commit_release_wait_start_tick = 0;
        startCommitControlGap(CommitControlGap::ReleaseToFinish);
        tccNotifyCommitReady();
    }
}

bool
TCCSequencer::tmCommit()
{
    if (!m_tm_active)
        return false;
    // A non-empty bounded-retry recovery acquires the token before its first
    // data access.  An empty recovery has no such access, so close that hole
    // at its first commit boundary.  This preserves the invariant that every
    // recovery attempt is serialized before it can complete.
    if (!m_commit_waiting && m_retry_bound_recovery_active &&
        !m_retry_bound_recovery_token_acquired) {
        if (!m_retry_bound_recovery_token_request_seen) {
            m_retry_bound_recovery_token_request_seen = true;
            m_retry_bound_recovery_token_request_tick = curTick();
        }
        if (!acquireForRetryBoundRecovery()) {
            m_retry_bound_recovery_waiting = true;
            ++m_tcc_retry_bound_recovery_acquire_stalls;
            return false;
        }
        m_retry_bound_recovery_waiting = false;
    }
    if (!m_commit_waiting && expireLogicalExecutionDeadline(false)) {
        tmAbort(false, false, false, true);
        return false;
    }
    if (!m_commit_waiting) {
        retireLogicalExecutionDeadline(true);
        DPRINTF(RubySequencer,
                "TCC_TRACE {\"event\":\"COMMIT_START\",\"core\":%u,"
                "\"tx\":%llu}\n", m_version,
                static_cast<unsigned long long>(m_transaction_serial));
        m_commit_waiting = true;
        m_commit_attempt_tick = curTick();
        if (m_retry_bound_recovery_token_acquired) {
            fatal_if(m_retry_bound_recovery_commit_seen,
                     "TCC context %u recovery transaction %llu recorded "
                     "multiple first commit attempts", m_version,
                     static_cast<unsigned long long>(m_transaction_serial));
            m_retry_bound_recovery_commit_seen = true;
            m_retry_bound_recovery_commit_tick = curTick();
        }
        finishExecutionPhase();
        armLogicalTerminalPretokenDeadline();
    }
    if (m_doomed) {
        fatal_if(m_commit_data_sent,
                 "TCC context %u became doomed after commit-data collection",
                 m_version);
        tmAbort(true);
        return false;
    }
    if (!empty()) {
        tmAbort(true, true);
        return false;
    }
    if (m_ordered &&
        !m_ruby_system->tccOrderedCanCommit(m_sequence, m_phase)) {
        ++m_tcc_order_waits;
        return false;
    }

    if (m_ruby_system->tccTimestampCommitArbiter() &&
        !m_ruby_system->tccTimestampCanCommit(m_version)) {
        if (!m_timestamp_order_wait_active) {
            m_timestamp_order_wait_active = true;
            m_timestamp_order_wait_start_tick = curTick();
        }
        ++m_tcc_timestamp_order_waits;
        return false;
    }
    finishTimestampOrderWait();

    if (m_conflict_aware_commit_deferral && !m_commit_token_acquired &&
        m_ruby_system->tccShouldDeferCommit(
            m_version, m_commit_attempt_tick, m_write_lines)) {
        if (!m_conflict_commit_deferral_active) {
            m_conflict_commit_deferral_active = true;
            m_conflict_commit_deferral_start_tick = curTick();
            ++m_tcc_conflict_commit_deferred_transactions;
        }
        const uint64_t elapsed = static_cast<uint64_t>(ticksToCycles(
            curTick() - m_conflict_commit_deferral_start_tick));
        if (elapsed < m_conflict_aware_commit_max_cycles) {
            ++m_tcc_conflict_commit_deferral_checks;
            return false;
        }
        ++m_tcc_conflict_commit_deferral_overrides;
        finishConflictCommitDeferral();
    } else {
        finishConflictCommitDeferral();
    }

    const int64_t retry_priority_blocker =
        m_retry_priority_deferral && !m_commit_token_acquired &&
            !m_retry_priority_budget_exhausted
        ? m_ruby_system->tccRetryPriorityBlocker(
              m_version, m_consecutive_conflict_aborts, m_begin_tick,
              m_write_lines)
        : -1;
    if (retry_priority_blocker >= 0) {
        recordRetryPriorityBlocker(retry_priority_blocker);
        if (!m_retry_priority_deferral_active) {
            m_retry_priority_deferral_active = true;
            m_retry_priority_deferral_start_tick = curTick();
            ++m_tcc_retry_priority_deferred_transactions;
            if (m_retry_priority_exclusive)
                ++m_tcc_retry_priority_exclusive_blocks;
            const uint64_t serial = m_transaction_serial;
            const Tick start_tick = m_retry_priority_deferral_start_tick;
            const uint64_t remaining = m_retry_priority_max_cycles -
                m_retry_priority_consumed_cycles;
            schedule(new EventFunctionWrapper(
                [this, serial, start_tick] {
                    if (m_tm_active && m_commit_waiting &&
                        m_retry_priority_deferral_active &&
                        m_transaction_serial == serial &&
                        m_retry_priority_deferral_start_tick == start_tick) {
                        tccNotifyCommitReady();
                    }
                }, "TCC retry-priority deadline"),
                clockEdge(Cycles(remaining)));
        }
        const uint64_t elapsed = m_retry_priority_consumed_cycles +
            static_cast<uint64_t>(ticksToCycles(
                curTick() - m_retry_priority_deferral_start_tick));
        if (elapsed < m_retry_priority_max_cycles) {
            ++m_tcc_retry_priority_deferral_checks;
            return false;
        }
        ++m_tcc_retry_priority_deferral_overrides;
        finishRetryPriorityDeferral();
        m_retry_priority_budget_exhausted = true;
    } else {
        finishRetryPriorityDeferral();
    }

    if (!m_commit_data_sent) {
        // Strict FIFO admission precedes commit-data preparation.  This puts
        // owner-busy and head-of-line preparation delay inside one global,
        // starvation-free order instead of letting contenders race outside
        // the queue after every token release.
        if (m_ruby_system->tccFairCommitArbiter() &&
            !m_commit_token_acquired) {
            m_ruby_system->tccRegisterCommitRequest(m_version);
            if (!m_ruby_system->tccCommitMayPrepare(m_version)) {
                const int64_t blocker =
                    m_ruby_system->tccCommitBlocker(m_version);
                if (blocker >= 0)
                    recordTokenBlocker(blocker);
                ++m_tcc_commit_retries;
                validateTransactionState("FIFO pre-admission wait");
                return false;
            }
        }
        if (m_commit_control_gap == CommitControlGap::DataSourceToCollect)
            finishCommitControlGap(CommitControlGap::DataSourceToCollect);
        if (!prepareCommitData()) {
            if (!m_tm_active)
                return false;
            ++m_tcc_commit_data_source_waits;
            ++m_current_data_source_waits;
            if (m_commit_prepare_waiting_for_owner &&
                m_event_driven_commit) {
                if (!m_commit_data_prepare_wait_active) {
                    m_commit_data_prepare_wait_active = true;
                    m_commit_data_prepare_wait_start_tick = curTick();
                }
                ++m_tcc_commit_prepare_owner_event_suspends;
                validateTransactionState("commit owner event wait");
                return false;
            }
            ++m_tcc_commit_prepare_poll_fallbacks;
            m_commit_prepare_waiting_for_owner = false;
            scheduleCommitDataSourceRetry();
            return false;
        }
        if (m_test_pretoken_delay_active)
            return false;
        const bool inject_test_delay = m_test_pretoken_delay_cycles &&
            !m_test_pretoken_delay_consumed &&
            (!m_test_pretoken_delay_once ||
             !m_test_pretoken_delay_injected);
        if (inject_test_delay) {
            const uint64_t serial = m_transaction_serial;
            m_test_pretoken_delay_consumed = true;
            m_test_pretoken_delay_active = true;
            m_test_pretoken_delay_injected = true;
            ++m_tcc_test_pretoken_delay_activations;
            DPRINTF(RubySequencer,
                    "TCC_TRACE {\"event\":\"PRETOKEN_TEST_PAUSE\","
                    "\"core\":%u,\"tx\":%llu,\"cycles\":%u}\n",
                    m_version,
                    static_cast<unsigned long long>(serial),
                    m_test_pretoken_delay_cycles);
            schedule(new EventFunctionWrapper(
                [this, serial] {
                    if (!m_test_pretoken_delay_active ||
                        m_transaction_serial != serial) {
                        return;
                    }
                    m_test_pretoken_delay_active = false;
                    DPRINTF(RubySequencer,
                            "TCC_TRACE {\"event\":"
                            "\"PRETOKEN_TEST_RELEASE\",\"core\":%u,"
                            "\"tx\":%llu}\n",
                            m_version,
                            static_cast<unsigned long long>(serial));
                    tccNotifyCommitReady();
                }, "TCC verification pre-token delay"),
                clockEdge(Cycles(m_test_pretoken_delay_cycles)));
            validateTransactionState("verification pre-token delay");
            return false;
        }
        for (const auto &[line, version] : m_read_versions) {
            if (m_ruby_system->tccVersion(line) != version) {
                tmAbort(true);
                return false;
            }
        }
        for (const auto &[line, version] : m_read_victim) {
            if (m_ruby_system->tccVersion(line) != version) {
                tmAbort(true);
                return false;
            }
        }
        if (!m_commit_service_wait_active) {
            m_commit_service_wait_active = true;
            m_commit_service_wait_start_tick = curTick();
        }
        if (!tryAcquireCommitToken())
            return false;
        fatal_if(!m_commit_data_prepared ||
                     m_prepared_commit_lines.size() != m_write_lines.size(),
                 "TCC context %u acquired token without complete commit data",
                 m_version);
        for (const auto &[line, version] : m_prepared_commit_versions) {
            fatal_if(m_ruby_system->tccVersion(line) != version,
                     "TCC context %u acquired token with stale baseline line "
                     "%#llx", m_version,
                     static_cast<unsigned long long>(line));
        }
        for (const auto &[line, version] : m_read_versions) {
            fatal_if(m_ruby_system->tccVersion(line) != version,
                     "TCC context %u read-set changed during token grant",
                     m_version);
        }
        for (const auto &[line, version] : m_read_victim) {
            fatal_if(m_ruby_system->tccVersion(line) != version,
                     "TCC context %u victim read-set changed during token grant",
                     m_version);
        }
        validateTransactionState("commit token grant");
    } else {
        fatal_if(!m_commit_token_acquired || !m_commit_data_prepared,
                 "TCC context %u lost commit state after data collection",
                 m_version);
    }
    const uint64_t block_size = m_ruby_system->getBlockSizeBytes();
    const uint64_t packet_bytes = m_prepared_packet_bytes;
    fatal_if(m_commit_packet_ready && packet_bytes != m_commit_packet_bytes,
             "TCC context %u transaction %llu changed commit packet size "
             "after packet readiness (%llu -> %llu bytes)",
             m_version,
             static_cast<unsigned long long>(m_transaction_serial),
             static_cast<unsigned long long>(m_commit_packet_bytes),
             static_cast<unsigned long long>(packet_bytes));
    if (!m_commit_data_sent && !m_commit_packet_ready) {
        if (!m_packet_wait_active) {
            m_packet_wait_active = true;
            m_packet_wait_start_tick = curTick();
            armProtectedServicePhase(
                ProtectedServicePhase::Packet, tokenHoldBudget().packet);
        }
        if (!m_ruby_system->tccCommitPacketReady(m_version, packet_bytes)) {
            ++m_tcc_network_waits;
            return false;
        }
        retireProtectedServicePhase(ProtectedServicePhase::Packet);
        finishPacketWait();
        m_commit_packet_bytes = packet_bytes;
        m_commit_packet_ready = true;
        validateTransactionState("commit packet ready");
    }

    if (!m_commit_data_sent) {
        m_commit_data_order = m_ruby_system->tccCommitSequence() + 1;
        m_commit_data_acks_pending = m_prepared_commit_lines.size();
        m_commit_data_sent = true;
        if (m_commit_data_acks_pending) {
            m_commit_data_wait_start_tick = curTick();
            armProtectedServicePhase(
                ProtectedServicePhase::Collect, tokenHoldBudget().collect);
        }
        for (const auto &[line, data] : m_prepared_commit_lines) {
            DPRINTF(RubySequencer,
                    "TCC_TRACE {\"event\":\"COMMIT_COLLECT\","
                    "\"core\":%u,\"tx\":%llu,\"order\":%llu,"
                    "\"line\":%llu}\n",
                    m_version,
                    static_cast<unsigned long long>(m_transaction_serial),
                    static_cast<unsigned long long>(m_commit_data_order),
                    static_cast<unsigned long long>(line));
            injectCommitData(line, m_commit_data_order, data);
            ++m_tcc_commit_data_messages;
            m_tcc_commit_data_bytes += block_size;
        }
        DPRINTF(RubySequencer,
                "TCC_COMMIT_PHASE core=%u tx=%llu phase=collect lines=%llu "
                "order=%llu\n", m_version,
                static_cast<unsigned long long>(m_transaction_serial),
                static_cast<unsigned long long>(m_write_lines.size()),
                static_cast<unsigned long long>(m_commit_data_order));
        validateTransactionState("commit data sent");
    }
    if (m_commit_data_acks_pending) {
        ++m_tcc_network_waits;
        return false;
    }
    if (!m_commit_publish_sent && !m_write_lines.empty())
        finishCommitControlGap(CommitControlGap::CollectToPublish);

    if (!m_commit_publish_sent) {
        const bool selective_commit = m_selective_commit_broadcast &&
            m_write_lines.size() >= m_selective_commit_min_lines;
        if (selective_commit) {
            ++m_tcc_selective_commit_packets;
            m_tcc_selective_commit_lines += m_write_lines.size();
        } else if (m_selective_commit_broadcast) {
            ++m_tcc_selective_fallback_packets;
        }

        m_commit_publish_sent = true;
        m_commit_install_acks_pending = m_write_lines.size();
        m_commit_publish_wait_start_tick = m_write_lines.empty() ? 0 : curTick();
        if (!m_write_lines.empty()) {
            armProtectedServicePhase(
                ProtectedServicePhase::Publish, tokenHoldBudget().publish);
        }
        m_commit_install_wait_active = !m_write_lines.empty();
        m_commit_l1_publish_wait_active = !m_write_lines.empty();
        m_commit_install_completion_tick = 0;
        m_commit_l1_publish_completion_tick = 0;
        for (Addr line : m_write_lines) {
            if (m_dcache->isTagPresent(line))
                m_dcache->deallocate(line);
            if (m_icache != m_dcache && m_icache->isTagPresent(line))
                m_icache->deallocate(line);
            m_ruby_system->tccBumpVersion(line);
            protocolAuthoritativeLines.insert(line);

            NetDest destinations = m_ruby_system->tccCommitDestinations(
                line, m_version, selective_commit);
            const uint64_t recipients = destinations.count();
            m_commit_publish_acks_pending += recipients;
            m_tcc_commit_recipients += recipients;
            if (selective_commit) {
                const uint64_t baseline =
                    m_ruby_system->tccSequencerCount();
                fatal_if(recipients > baseline,
                         "Selective TCC destination count exceeds L1 count");
                m_tcc_commit_recipients_saved += baseline - recipients;
            }
            if (destinations.isEmpty())
                ++m_tcc_commit_lines_without_recipients;
            DPRINTF(RubySequencer,
                    "TCC_TRACE {\"event\":\"COMMIT_PUBLISH\","
                    "\"core\":%u,\"tx\":%llu,\"order\":%llu,"
                    "\"line\":%llu,\"recipients\":%llu}\n",
                    m_version,
                    static_cast<unsigned long long>(m_transaction_serial),
                    static_cast<unsigned long long>(m_commit_data_order),
                    static_cast<unsigned long long>(line),
                    static_cast<unsigned long long>(recipients));
            injectCommitLine(line, m_commit_data_order, destinations);
        }
        if (m_commit_install_acks_pending >
            m_tcc_max_commit_install_acks_per_transaction.value()) {
            m_tcc_max_commit_install_acks_per_transaction =
                m_commit_install_acks_pending;
        }
        if (m_commit_publish_acks_pending >
            m_tcc_max_commit_publish_acks_per_transaction.value()) {
            m_tcc_max_commit_publish_acks_per_transaction =
                m_commit_publish_acks_pending;
        }
        if (!m_write_lines.empty() && !m_commit_publish_acks_pending)
            finishCommitL1PublishWait();
        DPRINTF(RubySequencer,
                "TCC_COMMIT_PHASE core=%u tx=%llu phase=publish lines=%llu "
                "l1_acks=%llu install_acks=%llu order=%llu\n", m_version,
                static_cast<unsigned long long>(m_transaction_serial),
                static_cast<unsigned long long>(m_write_lines.size()),
                static_cast<unsigned long long>(
                    m_commit_publish_acks_pending),
                static_cast<unsigned long long>(
                    m_commit_install_acks_pending),
                static_cast<unsigned long long>(m_commit_data_order));
    }
    if (m_commit_install_acks_pending || m_commit_publish_acks_pending) {
        ++m_tcc_network_waits;
        return false;
    }
    if (!m_commit_release_sent && !m_write_lines.empty())
        finishCommitControlGap(CommitControlGap::PublishToRelease);

    if (!m_commit_release_sent) {
        m_commit_release_sent = true;
        DPRINTF(RubySequencer,
                "TCC_TRACE {\"event\":\"COMMIT_LINEARIZE\",\"core\":%u,"
                "\"tx\":%llu,\"order\":%llu}\n",
                m_version,
                static_cast<unsigned long long>(m_transaction_serial),
                static_cast<unsigned long long>(m_commit_data_order));
        m_commit_release_acks_pending = m_write_lines.size();
        m_commit_release_wait_start_tick =
            m_write_lines.empty() ? 0 : curTick();
        if (!m_write_lines.empty()) {
            armProtectedServicePhase(
                ProtectedServicePhase::Release, tokenHoldBudget().release);
        }
        for (Addr line : m_write_lines) {
            DPRINTF(RubySequencer,
                    "TCC_TRACE {\"event\":\"COMMIT_RELEASE\","
                    "\"core\":%u,\"tx\":%llu,\"order\":%llu,"
                    "\"line\":%llu}\n",
                    m_version,
                    static_cast<unsigned long long>(m_transaction_serial),
                    static_cast<unsigned long long>(m_commit_data_order),
                    static_cast<unsigned long long>(line));
            injectCommitRelease(line, m_commit_data_order);
        }
        DPRINTF(RubySequencer,
                "TCC_COMMIT_PHASE core=%u tx=%llu phase=release lines=%llu "
                "order=%llu\n", m_version,
                static_cast<unsigned long long>(m_transaction_serial),
                static_cast<unsigned long long>(m_write_lines.size()),
                static_cast<unsigned long long>(m_commit_data_order));
    }
    if (m_commit_release_acks_pending) {
        ++m_tcc_network_waits;
        return false;
    }
    if (!m_write_lines.empty())
        finishCommitControlGap(CommitControlGap::ReleaseToFinish);

    DPRINTF(RubySequencer,
            "TCC_TRACE {\"event\":\"COMMIT_END\",\"core\":%u,\"tx\":%llu}\n",
            m_version, static_cast<unsigned long long>(m_transaction_serial));
    m_tm_read_lines += m_read_versions.size() + m_read_victim.size();
    recordCommitProgress();
    if (m_retry_bound_recovery_active)
        ++m_tcc_retry_bound_recovery_commits;
    finishLogicalResponseCommit();
    finishRetryEpisode(true);
    recordTerminalEvent();
    ++m_tm_commits;
    ++m_tcc_commit_packets;
    m_tcc_commit_packet_lines += m_write_lines.size();
    m_tcc_commit_packet_bytes += packet_bytes;
    if (m_write_lines.size() > m_write_set_capacity)
        ++m_tcc_oversize_commit_packets;
    m_ruby_system->tccReleaseCommit(m_version, true);
    finishCommitServiceWait(true);
    finishCommitWait(true);
    clearTransaction(true);
    m_consecutive_conflict_aborts = 0;
    m_restart_backoff_cycles = 1;
    if (m_continuous_transactions) {
        fatal_if(!tmBegin(), "Failed to start continuous TCC transaction");
        ++m_tcc_continuous_begins;
    }
    return true;
}

void
TCCSequencer::tccObserveCommitLine(
    Addr line, uint64_t source, uint64_t commit_order)
{
    if (source == m_version)
        return;
    fatal_if(m_commit_token_acquired,
             "TCC context %u observed commit line %#llx from context %llu "
             "(order %llu) while holding the commit token",
             m_version, static_cast<unsigned long long>(line),
             static_cast<unsigned long long>(source),
             static_cast<unsigned long long>(commit_order));
    ++m_tcc_observed_commits;
    if (m_tm_active && !m_doomed && readSetContains(line)) {
        m_doomed = true;
        m_doomed_by_conflict = true;
        recordConflictProgress();
        ++m_tm_remote_conflicts;
        if (m_eager_conflict_abort) {
            ++m_tcc_eager_conflict_aborts;
            pseudo_inst::scheduleTmConflictRestart(m_version, false);
        }
    }
}

void
TCCSequencer::tccObserveForeignWrite(Addr line)
{
    if (!m_tm_active || m_doomed || !readSetContains(line))
        return;

    // A compatibility store is immediately visible and cannot be undone by
    // this transaction's rollback.  Once permission to commit is held, such
    // a store would violate the protected-commit model; reject it explicitly.
    fatal_if(m_commit_token_acquired,
             "Nontransactional write hit a TCC commit-permission holder: "
             "core=%u line=%#llx", m_version,
             static_cast<unsigned long long>(line));
    m_doomed = true;
    m_doomed_by_conflict = true;
    recordConflictProgress();
    ++m_tm_remote_conflicts;
    ++m_tcc_foreign_write_dooms;
    if (m_eager_conflict_abort) {
        ++m_tcc_eager_conflict_aborts;
        pseudo_inst::scheduleTmConflictRestart(m_version, false);
    }
}

} // namespace ruby
} // namespace gem5

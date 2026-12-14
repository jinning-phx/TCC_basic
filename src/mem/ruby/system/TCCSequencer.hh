/*
 * Transactional Coherence and Consistency sequencer for gem5 v25.
 *
 * Transactional stores are byte-buffered here and never enter Ruby before
 * commit.  Loads use ordinary clean Ruby lines, with read-your-writes
 * overlay, while a system-wide version map validates the speculative reads.
 */

#ifndef __MEM_RUBY_SYSTEM_TCCSEQUENCER_HH__
#define __MEM_RUBY_SYSTEM_TCCSEQUENCER_HH__

#include <array>
#include <map>
#include <set>
#include <unordered_set>
#include <vector>

#include "base/statistics.hh"
#include "mem/ruby/common/NetDest.hh"
#include "mem/ruby/system/Sequencer.hh"
#include "params/TCCSequencer.hh"

namespace gem5
{
namespace ruby
{

class TCCSequencer : public Sequencer
{
  public:
    using Params = TCCSequencerParams;
    TCCSequencer(const Params &p);
    ~TCCSequencer() override;

    /** Return the TCC sequencer associated with a CPU context, if any. */
    static TCCSequencer *forContext(ContextID context_id);

    RequestStatus makeRequest(PacketPtr pkt) override;
    bool consumeImmediateResponse(PacketPtr pkt) override;
    bool consumeBackingStoreBypass(PacketPtr pkt) override;
    void tccPostBackingStoreAccess(PacketPtr pkt) override;
    void tccFunctionalWrite(PacketPtr pkt) override;
    void tccPostFunctionalRead(PacketPtr pkt) override;

    bool tmBegin();
    bool tmBeginOrdered(uint64_t sequence, uint64_t phase);
    bool tmBeginPhase();
    void tmAdvancePhase();
    /** Obtain commit permission before an irreversible SE syscall. */
    bool tmIoBegin();
    bool tmCommit();
    void tmAbort(bool conflict = false, bool outstanding = false,
                 bool restart = false, bool deadline = false);
    bool tmActive() const { return m_tm_active; }
    bool tmDoomed() const { return m_doomed; }
    bool tmConsumeRestartPending();
    bool tmRestart();
    Cycles tmRestartBackoffCycles();
    void tccRecordRestartScheduled();
    void tccRecordRestartEventAttempt();
    void tccRecordRestartSuspendBlocked(unsigned wait_class);
    void tccRecordRestartReady();
    bool tmCommitWaiting() const
    { return m_tm_active && m_commit_waiting; }
    bool tmCommitTokenAcquired() const { return m_commit_token_acquired; }
    bool tccCommitTokenReads(Addr line) const
    {
        return m_tm_active && m_commit_token_acquired &&
               readSetContains(line);
    }
    /** Verification-only observation of the prepared-before-token gate. */
    bool tccTestPretokenDelayActive() const
    { return m_test_pretoken_delay_active; }
    Tick tmCommitAttemptTick() const { return m_commit_attempt_tick; }
    Tick tmBeginTick() const { return m_begin_tick; }
    uint64_t tmTimestamp() const
    {
        return m_tm_active ? m_transaction_timestamp : m_restart_timestamp;
    }
    bool tmTimestampBlocksCommit() const
    { return m_tm_active || m_restart_timestamp_valid; }
    uint64_t tmConsecutiveConflictAborts() const
    { return m_consecutive_conflict_aborts; }
    uint64_t tmTransactionSerial() const { return m_transaction_serial; }
    bool tccEventDrivenCommit() const { return m_event_driven_commit; }
    bool tccCommitReadyReadConflict(
        const std::set<Addr> &write_lines) const;
    bool tccRetryPriorityBlocks(
        const std::set<Addr> &write_lines) const;
    void tccRecordCommitSuspend();
    void tccRecordEventCommitCompletion();
    void tccNotifyCommitReady();
    void tccRecordFifoEnqueue(
        uint64_t requests_ahead, Tick enqueue_tick, Tick grant_ready_tick,
        bool idle_head_admission);
    void tccRecordFifoShiftedBack();
    void tccRecordFifoGrant(
        Tick enqueue_tick, Tick grant_ready_tick,
        bool idle_head_admission);
    void tccRecordFifoReleaseToGrant(Tick release_tick);
    void tccRecordFifoHeadTransferToGrant(Tick transfer_tick);
    void tccRecordFifoHandoffStart(Tick start_tick, bool token_release);
    void tccAbortFifoHandoffDeadline(
        Tick start_tick, bool asynchronous);
    void tccRecordFifoHandoffDeadlineStaleEvent();
    void tccRecordFifoHandoffTestDelayActivation();
    void tccRecordFifoCancel();
    bool tccEnforceReleaseToGrantDeadline() const
    { return m_enforce_release_to_grant_deadline; }
    bool tccFifoHandoffDeadlineArmed() const
    { return m_fifo_handoff_deadline_armed; }
    bool tccFifoRuntimeDeadlineEligible() const
    { return m_tm_active && m_commit_waiting && !m_overflow_serialized; }
    unsigned tccReleaseToGrantBoundCycles() const
    { return m_bound_release_to_grant_cycles; }
    unsigned tccTestReleaseToGrantDelayCycles() const
    { return m_test_release_to_grant_delay_cycles; }
    bool tccTestReleaseToGrantDelayOnce() const
    { return m_test_release_to_grant_delay_once; }
    Tick tccClockPeriodTicks() const { return clockPeriod(); }

    /** Retry a CPU request stalled while waiting for overflow serialization. */
    void tccRetryOverflowRequest();
    void tccRetryNetworkRequest();
    bool tccDataRequestsDrained() const;

    void tccObserveCommitLine(
        Addr line, uint64_t source, uint64_t commit_order) override;
    void tccObserveOverflowWriteAck(Addr line, uint64_t serial) override;
    /** Doom a speculative reader after a nontransactional Ruby store. */
    void tccObserveForeignWrite(Addr line);
    void tccObserveCommitDataAck(
        Addr line, uint64_t commit_order) override;
    void tccObserveCommitInstallAck(
        Addr line, uint64_t commit_order) override;
    void tccObserveCommitPublishAck(
        Addr line, uint64_t commit_order) override;
    void tccObserveCommitReleaseAck(
        Addr line, uint64_t commit_order) override;

  protected:
    void tccPostDataAccess(
        PacketPtr pkt, DataBlock &data, bool llsc_success) override;

  private:
    static std::map<ContextID, TCCSequencer *> s_by_context;
    // Serializes compatibility RMWs that gem5 exposes as one packet (RISC-V
    // AMO/swap) as well as the paired read/write halves of x86 locked RMWs.
    static std::map<Addr, TCCSequencer *> s_compat_rmw_owners;

    Addr lineAddress(Addr address) const;
    bool readSetContains(Addr line) const;
    bool readWouldOverflow(Addr address) const;
    bool writeBytesWouldOverflow(PacketPtr pkt) const;
    bool writeLinesWouldOverflow(PacketPtr pkt) const;
    bool acquireForOverflow();
    bool acquireForRetryBoundRecovery();
    bool tryAcquireCommitToken();
    void armFifoIdleHeadDeadline();
    void disarmFifoIdleHeadDeadline();
    bool abortIfFifoIdleHeadDeadlineExpired(bool asynchronous);
    void disarmFifoHandoffDeadline();
    void recordFifoHandoffGrant(Tick start_tick, bool token_release);
    void rememberReadVersion(Addr address);
    bool loadFullyBuffered(PacketPtr pkt) const;
    void overlayBufferedBytes(PacketPtr pkt) const;
    void bufferStoreBytes(PacketPtr pkt, const uint8_t *data, unsigned size,
                          const char *trace_event);
    void bufferStore(PacketPtr pkt);
    void flushBufferedLine(Addr line);
    void writeThroughBytes(Addr address, const uint8_t *bytes, unsigned size);
    void writeThroughPacket(PacketPtr pkt);
    void injectNextOverflowWrite();
    void scheduleOverflowQuiescenceRetry();
    void traceBytes(const char *event, PacketPtr pkt,
                    const uint8_t *data) const;
    void tracePacketBytes(const char *event, PacketPtr pkt) const;
    void traceNonTransactionalStore(PacketPtr pkt,
                                    const DataBlock &data) const;
    void markImmediate(PacketPtr pkt);
    struct TokenHoldBudget
    {
        uint64_t packet = 0;
        uint64_t collect = 0;
        uint64_t install = 0;
        uint64_t l1Publish = 0;
        uint64_t publish = 0;
        uint64_t release = 0;
        uint64_t control = 0;
        uint64_t total = 0;
    };

    enum class CommitControlGap
    {
        None,
        DataSourceToCollect,
        CollectToPublish,
        PublishToRelease,
        ReleaseToFinish,
    };

    enum class ProtectedServicePhase : uint8_t
    {
        None,
        Packet,
        Collect,
        Publish,
        Release,
    };

    // Stable numeric encoding exported through
    // m_tcc_max_logical_attempt_terminal_blocker_class.  This is an
    // observation taxonomy, not a new transaction state machine.
    enum class LogicalAttemptBlocker : uint8_t
    {
        None = 0,
        Conflict = 1,
        OutstandingRequest = 2,
        Execution = 3,
        TimestampOrder = 4,
        ConflictDeferral = 5,
        RetryPriority = 6,
        CommitArbitration = 7,
        DataSource = 8,
        PacketNetwork = 9,
        DeadlineOther = 10,
        TerminalOther = 11,
    };

    void finishCommitWait(bool committed);
    void finishCommitServiceWait(bool committed);
    void finishTimestampOrderWait();
    void finishConflictCommitDeferral();
    void finishRetryPriorityDeferral();
    void finishExecutionPhase();
    void finishRetryBoundRecoveryTiming(bool committed);
    void recordTokenBlocker(int64_t blocker);
    void finishTokenBlockerSegment();
    void finishTokenWait();
    void finishTokenHold(bool committed);
    void armProtectedTokenDeadline();
    void retireProtectedTokenDeadline(bool committed);
    void armProtectedServicePhase(
        ProtectedServicePhase phase, uint64_t bound);
    void retireProtectedServicePhase(ProtectedServicePhase phase);
    void cancelProtectedServicePhase();
    static const char *protectedServicePhaseName(ProtectedServicePhase phase);
    TokenHoldBudget tokenHoldBudget() const;
    uint64_t tokenHoldBoundCycles() const;
    uint64_t logicalAttemptBoundCycles() const;
    void refreshLogicalResponseBounds();
    uint64_t fifoWclBoundCycles() const;
    uint64_t fifoEndToEndBoundCycles() const;
    void finishPacketWait();
    void finishCommitInstallWait();
    void finishCommitL1PublishWait();
    void finishCommitPublishPhase();
    void finishCommitDataPrepareWait();
    void scheduleCommitDataSourceRetry();
    bool recordCommitPrepareFailure(const char *reason);
    bool prepareCommitData();
    void startCommitControlGap(CommitControlGap gap);
    void finishCommitControlGap(CommitControlGap expected);
    void recordRetryPriorityBlocker(int64_t blocker);
    uint64_t currentInstructionCount() const;
    void recordConflictProgress();
    void recordCommitProgress();
    void recordRestartableAbort(bool conflict, bool deadline);
    void finishRetryEpisode(bool committed);
    void startLogicalResponseAttempt();
    void armLogicalExecutionDeadline();
    void retireLogicalExecutionDeadline(bool terminal_request);
    bool expireLogicalExecutionDeadline(bool asynchronous);
    void armLogicalTerminalPretokenDeadline();
    void retireLogicalTerminalPretokenDeadline(bool token_acquired);
    bool expireLogicalTerminalPretokenDeadline(bool asynchronous);
    void recordLogicalResponseAbort(
        bool restartable, bool entered_commit, bool conflict,
        bool outstanding, bool deadline);
    void recordLogicalAttemptPhases(
        Tick total, bool committed, bool entered_commit, bool conflict,
        bool outstanding, bool deadline);
    void finishLogicalResponseCommit();
    void resetLogicalResponseTiming();
    void armLogicalRetryGapDeadline();
    void retireLogicalRetryGapDeadline();
    bool expireLogicalRetryGapDeadline(bool asynchronous);
    void validateTransactionState(const char *where) const;
    void recordTerminalEvent();
    void clearTransaction(bool committed);
    bool buildCommitLine(
        Addr line, DataBlock &data, uint64_t &baseline_version,
        bool &uses_baseline) const;
    void injectCommitData(Addr line, uint64_t order, const DataBlock &data);
    void injectCommitLine(
        Addr line, uint64_t order, const NetDest &destinations);
    void injectCommitRelease(Addr line, uint64_t order);

    CacheMemory *m_icache;
    CacheMemory *m_dcache;
    const unsigned m_write_buffer_capacity;
    const unsigned m_write_set_capacity;
    const unsigned m_commit_line_capacity;
    const unsigned m_read_set_capacity;
    const bool m_continuous_transactions;
    const unsigned m_conflict_backoff_base_cycles;
    const unsigned m_conflict_backoff_max_cycles;
    const unsigned m_conflict_backoff_core_skew_cycles;
    const bool m_eager_conflict_abort;
    const bool m_selective_commit_broadcast;
    const unsigned m_selective_commit_min_lines;
    const bool m_event_driven_commit;
    const bool m_conflict_aware_commit_deferral;
    const unsigned m_conflict_aware_commit_max_cycles;
    const bool m_retry_priority_deferral;
    const bool m_retry_priority_exclusive;
    const unsigned m_retry_priority_min_aborts;
    const unsigned m_retry_priority_max_cycles;
    const unsigned m_retry_priority_progress_margin_instructions;
    const bool m_retry_abort_bound_check;
    const unsigned m_bound_retry_aborts;
    const bool m_enforce_retry_abort_bound;
    const bool m_retry_recovery_timing_check;
    const unsigned m_bound_recovery_pretoken_cycles;
    const unsigned m_bound_recovery_token_wait_cycles;
    const unsigned m_bound_recovery_execution_cycles;
    const unsigned m_bound_recovery_commit_cycles;
    const bool m_logical_response_bound_check;
    const unsigned m_bound_logical_attempt_cycles;
    const unsigned m_bound_logical_retry_gap_cycles;
    const bool m_abort_drain_bound_check;
    const unsigned m_bound_ifetch_response_cycles;
    const unsigned m_bound_data_response_cycles;
    const bool m_compose_logical_attempt_bound;
    const bool m_enforce_logical_execution_deadline;
    const unsigned m_bound_logical_execution_cycles;
    const bool m_enforce_logical_terminal_pretoken_deadline;
    const unsigned m_bound_logical_terminal_pretoken_cycles;
    const bool m_enforce_logical_retry_gap_deadline;
    const bool m_token_hold_bound_check;
    const bool m_fail_stop_protected_service_deadlines;
    const unsigned m_bound_collect_cycles_per_line;
    const unsigned m_bound_install_cycles_per_line;
    const unsigned m_bound_l1_ack_cycles_per_message;
    const unsigned m_bound_release_cycles_per_line;
    const unsigned m_bound_control_cycles;
    const bool m_fifo_wcl_bound_check;
    const unsigned m_bound_release_to_grant_cycles;
    const bool m_enforce_release_to_grant_deadline;
    const bool m_fifo_end_to_end_bound_check;
    const unsigned m_bound_idle_head_to_grant_cycles;
    const bool m_enforce_idle_head_to_grant_deadline;
    const bool m_bounded_commit_prepare;
    const unsigned m_commit_prepare_retry_budget;
    const unsigned m_test_pretoken_delay_cycles;
    const bool m_test_pretoken_delay_once;
    const unsigned m_test_release_to_grant_delay_cycles;
    const bool m_test_release_to_grant_delay_once;
    const unsigned m_test_retry_gap_extra_delay_cycles;

    bool m_tm_active = false;
    bool m_doomed = false;
    bool m_doomed_by_conflict = false;
    bool m_restart_pending = false;
    bool m_restart_ordered = false;
    bool m_commit_waiting = false;
    bool m_commit_service_wait_active = false;
    bool m_commit_token_acquired = false;
    bool m_timestamp_order_wait_active = false;
    bool m_conflict_commit_deferral_active = false;
    bool m_retry_priority_deferral_active = false;
    bool m_retry_priority_budget_exhausted = false;
    bool m_execution_phase_active = false;
    bool m_token_wait_active = false;
    bool m_token_hold_active = false;
    bool m_protected_token_deadline_armed = false;
    bool m_packet_wait_active = false;
    bool m_fifo_queue_active = false;
    bool m_fifo_admission_valid = false;
    bool m_fifo_idle_head_admission = false;
    bool m_fifo_idle_head_deadline_armed = false;
    bool m_fifo_handoff_deadline_armed = false;
    bool m_fifo_handoff_from_token_release = false;
    bool m_fifo_head_transfer_seen = false;
    bool m_overflow_serialized = false;
    bool m_io_serialized = false;
    bool m_retry_bound_recovery_active = false;
    bool m_retry_bound_recovery_token_acquired = false;
    bool m_retry_bound_recovery_waiting = false;
    bool m_retry_bound_recovery_token_request_seen = false;
    bool m_retry_bound_recovery_commit_seen = false;
    bool m_overflow_waiting = false;
    bool m_network_waiting = false;
    bool m_compat_write_waiting = false;
    bool m_overflow_quiescence_retry_scheduled = false;
    bool m_read_overflowed = false;
    bool m_write_overflowed = false;
    bool m_write_through_active = false;
    struct OverflowWriteSegment
    {
        Addr line;
        unsigned offset;
        std::vector<uint8_t> bytes;
    };
    PacketPtr m_overflow_packet = nullptr;
    std::vector<OverflowWriteSegment> m_overflow_segments;
    size_t m_overflow_segment_index = 0;
    bool m_overflow_segment_inflight = false;
    bool m_overflow_packet_ready = false;
    bool m_write_byte_overflowed = false;
    bool m_write_line_overflowed = false;
    bool m_ordered = false;
    bool m_commit_packet_ready = false;
    uint64_t m_commit_packet_bytes = 0;
    bool m_commit_data_prepared = false;
    bool m_test_pretoken_delay_active = false;
    bool m_test_pretoken_delay_consumed = false;
    bool m_test_pretoken_delay_injected = false;
    uint64_t m_prepared_commit_sequence = 0;
    uint64_t m_prepared_packet_bytes = 0;
    bool m_commit_data_sent = false;
    bool m_commit_data_source_retry_scheduled = false;
    bool m_commit_data_prepare_wait_active = false;
    bool m_commit_prepare_waiting_for_owner = false;
    bool m_commit_publish_sent = false;
    bool m_commit_release_sent = false;
    bool m_commit_install_wait_active = false;
    bool m_commit_l1_publish_wait_active = false;
    uint64_t m_commit_data_acks_pending = 0;
    uint64_t m_commit_install_acks_pending = 0;
    uint64_t m_commit_publish_acks_pending = 0;
    uint64_t m_commit_release_acks_pending = 0;
    uint64_t m_commit_data_order = 0;
    uint64_t m_commit_data_source_retry_serial = 0;
    Tick m_commit_data_prepare_wait_start_tick = 0;
    Tick m_commit_data_wait_start_tick = 0;
    Tick m_commit_publish_wait_start_tick = 0;
    Tick m_commit_release_wait_start_tick = 0;
    Tick m_commit_install_completion_tick = 0;
    Tick m_commit_l1_publish_completion_tick = 0;
    uint64_t m_restart_sequence = 0;
    uint64_t m_restart_phase = 0;
    uint64_t m_sequence = 0;
    uint64_t m_phase = 0;
    uint64_t m_thread_phase = 0;
    uint64_t m_transaction_timestamp = 0;
    uint64_t m_transaction_serial = 0;
    uint64_t m_last_terminal_serial = 0;
    uint64_t m_restart_timestamp = 0;
    bool m_restart_timestamp_valid = false;
    Tick m_begin_tick = 0;
    uint64_t m_begin_instruction = 0;
    Tick m_retry_bound_recovery_token_request_tick = 0;
    Tick m_retry_bound_recovery_token_acquire_tick = 0;
    Tick m_retry_bound_recovery_commit_tick = 0;
    Tick m_commit_attempt_tick = 0;
    Tick m_commit_service_wait_start_tick = 0;
    Tick m_timestamp_order_wait_start_tick = 0;
    Tick m_conflict_commit_deferral_start_tick = 0;
    Tick m_retry_priority_deferral_start_tick = 0;
    uint64_t m_retry_priority_consumed_cycles = 0;
    Tick m_token_wait_start_tick = 0;
    Tick m_token_hold_start_tick = 0;
    uint64_t m_protected_token_deadline_generation = 0;
    Tick m_protected_token_deadline_start_tick = 0;
    ProtectedServicePhase m_protected_service_phase =
        ProtectedServicePhase::None;
    uint64_t m_protected_service_phase_generation = 0;
    Tick m_protected_service_phase_start_tick = 0;
    uint64_t m_protected_service_phase_bound_cycles = 0;
    Tick m_packet_wait_start_tick = 0;
    Tick m_fifo_enqueue_tick = 0;
    Tick m_fifo_grant_ready_tick = 0;
    Tick m_fifo_admission_tick = 0;
    Tick m_fifo_idle_head_deadline_admission_tick = 0;
    Tick m_fifo_handoff_deadline_start_tick = 0;
    uint64_t m_fifo_idle_head_deadline_generation = 0;
    uint64_t m_fifo_requests_ahead = 0;
    int64_t m_token_blocker_context = -1;
    uint64_t m_token_blocker_transaction = 0;
    Tick m_token_blocker_start_tick = 0;
    int64_t m_retry_priority_blocker_context = -1;
    uint64_t m_retry_priority_blocker_transaction = 0;
    bool m_conflict_recorded_this_transaction = false;
    bool m_conflict_progress_pending = false;
    Tick m_first_conflict_tick = 0;
    uint64_t m_first_conflict_instruction = 0;
    uint64_t m_first_conflict_age_cycles = 0;
    uint64_t m_first_conflict_age_instructions = 0;
    uint64_t m_restart_backoff_cycles = 1;
    uint64_t m_consecutive_conflict_aborts = 0;
    uint64_t m_logical_retry_aborts = 0;
    uint64_t m_logical_retry_conflict_aborts = 0;
    uint64_t m_logical_retry_deadline_aborts = 0;
    bool m_retry_abort_bound_violation_recorded = false;
    bool m_logical_response_active = false;
    bool m_logical_response_gap_pending = false;
    bool m_logical_response_invalid_recovery_abort = false;
    bool m_logical_execution_deadline_armed = false;
    bool m_logical_terminal_pretoken_deadline_armed = false;
    bool m_logical_retry_gap_deadline_armed = false;
    bool m_logical_retry_gap_deadline_missed = false;
    Tick m_logical_response_start_tick = 0;
    Tick m_logical_response_last_abort_tick = 0;
    Tick m_logical_response_attempt_ticks = 0;
    Tick m_logical_response_gap_ticks = 0;
    uint64_t m_logical_response_attempt_count = 0;
    uint64_t m_logical_response_gap_count = 0;
    uint64_t m_logical_execution_deadline_generation = 0;
    Tick m_logical_execution_deadline_start_tick = 0;
    uint64_t m_logical_terminal_pretoken_deadline_generation = 0;
    Tick m_logical_terminal_pretoken_deadline_start_tick = 0;
    uint64_t m_logical_retry_gap_deadline_generation = 0;
    Tick m_logical_retry_gap_deadline_abort_tick = 0;
    bool m_logical_retry_gap_schedule_seen = false;
    bool m_logical_retry_gap_event_seen = false;
    bool m_logical_retry_gap_ready_seen = false;
    Tick m_logical_retry_gap_schedule_tick = 0;
    Tick m_logical_retry_gap_event_tick = 0;
    Tick m_logical_retry_gap_ready_tick = 0;
    static constexpr unsigned NumRestartSuspendWaitClasses = 8;
    std::array<Tick, NumRestartSuspendWaitClasses>
        m_logical_retry_gap_suspend_wait_ticks{};
    bool m_logical_retry_gap_suspend_wait_open = false;
    unsigned m_logical_retry_gap_suspend_wait_class = 0;
    Tick m_logical_retry_gap_suspend_wait_start_tick = 0;
    uint64_t m_current_packet_wait_cycles = 0;
    uint64_t m_current_collect_wait_cycles = 0;
    uint64_t m_current_install_wait_cycles = 0;
    uint64_t m_current_l1_publish_wait_cycles = 0;
    uint64_t m_current_publish_wait_cycles = 0;
    uint64_t m_current_release_wait_cycles = 0;
    CommitControlGap m_commit_control_gap = CommitControlGap::None;
    Tick m_commit_control_gap_start_tick = 0;
    uint64_t m_current_control_gap_cycles = 0;
    uint64_t m_current_data_source_waits = 0;
    uint64_t m_current_commit_prepare_failures = 0;

    std::map<Addr, uint64_t> m_read_versions;
    std::map<Addr, uint64_t> m_read_victim;
    std::map<Addr, uint8_t> m_write_buffer;
    std::set<Addr> m_write_lines;
    std::map<Addr, DataBlock> m_prepared_commit_lines;
    std::map<Addr, uint64_t> m_prepared_commit_versions;
    std::unordered_set<PacketPtr> m_immediate_packets;

    statistics::Scalar m_tm_begins;
    statistics::Scalar m_tm_commits;
    statistics::Scalar m_tm_aborts;
    statistics::Scalar m_tm_conflict_aborts;
    statistics::Scalar m_tm_deadline_aborts;
    statistics::Scalar m_tm_explicit_aborts;
    statistics::Scalar m_tm_restart_requests;
    statistics::Scalar m_tm_remote_conflicts;
    statistics::Scalar m_tcc_foreign_write_events;
    statistics::Scalar m_tcc_foreign_write_dooms;
    statistics::Scalar m_tm_read_lines;
    statistics::Scalar m_tm_write_bytes;
    statistics::Scalar m_tm_amo_ops;
    statistics::Scalar m_tm_lr_ops;
    statistics::Scalar m_tm_sc_ops;
    statistics::Scalar m_tm_max_read_set_lines;
    statistics::Scalar m_tm_max_write_buffer_bytes;
    statistics::Scalar m_tm_max_write_set_lines;
    statistics::Scalar m_tm_commit_wait_cycles;
    statistics::Scalar m_tm_max_commit_wait_cycles;
    statistics::Scalar m_tm_commit_wait_transactions;
    statistics::Distribution m_tm_commit_wait_distribution;
    statistics::Scalar m_tcc_commit_service_wait_cycles;
    statistics::Scalar m_tcc_max_commit_service_wait_cycles;
    statistics::Scalar m_tcc_commit_service_wait_transactions;
    statistics::Scalar m_tcc_commit_retries;
    statistics::Scalar m_tcc_commit_grants;
    statistics::Scalar m_tcc_commit_packets;
    statistics::Scalar m_tcc_commit_packet_lines;
    statistics::Scalar m_tcc_commit_packet_bytes;
    statistics::Scalar m_tcc_commit_data_messages;
    statistics::Scalar m_tcc_commit_data_bytes;
    statistics::Scalar m_tcc_commit_data_acks;
    statistics::Scalar m_tcc_commit_install_acks;
    statistics::Scalar m_tcc_commit_publish_acks;
    statistics::Scalar m_tcc_commit_release_acks;
    statistics::Scalar m_tcc_commit_data_wait_cycles;
    statistics::Scalar m_tcc_commit_publish_wait_cycles;
    statistics::Scalar m_tcc_commit_release_wait_cycles;
    statistics::Scalar m_tcc_commit_install_wait_cycles;
    statistics::Scalar m_tcc_commit_install_wait_transactions;
    statistics::Scalar m_tcc_max_commit_install_wait_cycles;
    statistics::Scalar m_tcc_commit_l1_publish_wait_cycles;
    statistics::Scalar m_tcc_commit_l1_publish_wait_transactions;
    statistics::Scalar m_tcc_max_commit_l1_publish_wait_cycles;
    statistics::Scalar m_tcc_max_commit_install_acks_per_transaction;
    statistics::Scalar m_tcc_max_commit_publish_acks_per_transaction;
    statistics::Scalar m_tcc_publish_install_tail_transactions;
    statistics::Scalar m_tcc_publish_l1_tail_transactions;
    statistics::Scalar m_tcc_publish_tied_tail_transactions;
    statistics::Scalar m_tcc_observed_commits;
    statistics::Scalar m_tcc_read_overflows;
    statistics::Scalar m_tcc_write_overflows;
    statistics::Scalar m_tcc_write_byte_overflows;
    statistics::Scalar m_tcc_write_line_overflows;
    statistics::Scalar m_tcc_oversize_commit_packets;
    statistics::Scalar m_tcc_overflow_serialized_transactions;
    statistics::Scalar m_tcc_io_serialized_transactions;
    statistics::Scalar m_tcc_order_waits;
    statistics::Scalar m_tcc_timestamp_order_waits;
    statistics::Scalar m_tcc_timestamp_wait_cycles;
    statistics::Scalar m_tcc_timestamp_wait_transactions;
    statistics::Scalar m_tcc_timestamp_max_wait_cycles;
    statistics::Scalar m_tcc_network_waits;
    statistics::Scalar m_tcc_network_blocked_requests;
    statistics::Scalar m_tcc_compat_write_token_stalls;
    statistics::Scalar m_tcc_write_through_bytes;
    statistics::Scalar m_tcc_write_through_acks;
    statistics::Scalar m_tcc_write_through_stalls;
    statistics::Scalar m_tcc_commit_data_source_waits;
    statistics::Scalar m_tcc_commit_prepare_owner_busy_waits;
    statistics::Scalar m_tcc_commit_prepare_line_source_waits;
    statistics::Scalar m_tcc_commit_prepare_snapshot_races;
    statistics::Scalar m_tcc_commit_prepare_owner_event_suspends;
    statistics::Scalar m_tcc_commit_prepare_poll_fallbacks;
    statistics::Scalar m_tcc_commit_data_prepare_wait_cycles;
    statistics::Scalar m_tcc_commit_data_prepare_wait_transactions;
    statistics::Scalar m_tcc_max_commit_data_prepare_wait_cycles;
    statistics::Scalar m_tcc_commit_data_reprepares;
    statistics::Scalar m_tcc_commit_prepare_failures;
    statistics::Scalar m_tcc_max_commit_prepare_failures_per_transaction;
    statistics::Scalar m_tcc_commit_prepare_budget_aborts;
    statistics::Scalar m_tcc_test_pretoken_delay_activations;
    statistics::Scalar m_tcc_continuous_begins;
    statistics::Scalar m_tcc_conflict_backoff_events;
    statistics::Scalar m_tcc_conflict_backoff_cycles;
    statistics::Scalar m_tcc_max_consecutive_conflict_aborts;
    statistics::Scalar m_tcc_eager_conflict_aborts;
    statistics::Scalar m_tcc_commit_recipients;
    statistics::Scalar m_tcc_commit_recipients_saved;
    statistics::Scalar m_tcc_commit_lines_without_recipients;
    statistics::Scalar m_tcc_selective_commit_packets;
    statistics::Scalar m_tcc_selective_commit_lines;
    statistics::Scalar m_tcc_selective_fallback_packets;
    statistics::Scalar m_tcc_commit_suspends;
    statistics::Scalar m_tcc_commit_wakeups;
    statistics::Scalar m_tcc_event_commit_completions;
    statistics::Scalar m_tcc_control_data_source_to_collect_cycles;
    statistics::Scalar m_tcc_control_data_source_to_collect_transitions;
    statistics::Scalar m_tcc_control_max_data_source_to_collect_cycles;
    statistics::Scalar m_tcc_control_collect_to_publish_cycles;
    statistics::Scalar m_tcc_control_collect_to_publish_transitions;
    statistics::Scalar m_tcc_control_max_collect_to_publish_cycles;
    statistics::Scalar m_tcc_control_publish_to_release_cycles;
    statistics::Scalar m_tcc_control_publish_to_release_transitions;
    statistics::Scalar m_tcc_control_max_publish_to_release_cycles;
    statistics::Scalar m_tcc_control_release_to_finish_cycles;
    statistics::Scalar m_tcc_control_release_to_finish_transitions;
    statistics::Scalar m_tcc_control_max_release_to_finish_cycles;
    statistics::Scalar m_tcc_checked_control_attributed_cycles;
    statistics::Scalar m_tcc_checked_control_unattributed_cycles;
    statistics::Scalar m_tcc_max_checked_control_attributed_cycles;
    statistics::Scalar m_tcc_max_checked_control_unattributed_cycles;
    statistics::Scalar m_tcc_control_accounting_checks;
    statistics::Scalar m_tcc_conflict_commit_deferral_checks;
    statistics::Scalar m_tcc_conflict_commit_deferred_transactions;
    statistics::Scalar m_tcc_conflict_commit_deferral_cycles;
    statistics::Scalar m_tcc_conflict_commit_deferral_overrides;
    statistics::Scalar m_tcc_retry_priority_deferral_checks;
    statistics::Scalar m_tcc_retry_priority_deferred_transactions;
    statistics::Scalar m_tcc_retry_priority_deferral_cycles;
    statistics::Scalar m_tcc_retry_priority_deferral_overrides;
    statistics::Scalar m_tcc_retry_priority_exclusive_blocks;
    statistics::Scalar m_tcc_retry_priority_blocker_switches;
    statistics::Scalar m_tcc_retry_priority_max_deferral_cycles;
    statistics::Scalar m_tcc_retry_priority_max_blocker_context;
    statistics::Scalar m_tcc_retry_priority_max_blocker_transaction;
    statistics::Scalar m_tcc_configured_retry_abort_bound;
    statistics::Scalar m_tcc_retry_abort_bound_checks;
    statistics::Scalar m_tcc_retry_abort_bound_violations;
    statistics::Scalar m_tcc_retry_abort_conflict_checks;
    statistics::Scalar m_tcc_retry_abort_deadline_checks;
    statistics::Scalar m_tcc_max_retry_aborts_in_episode;
    statistics::Scalar m_tcc_commits_after_retry;
    statistics::Scalar m_tcc_retry_episodes_censored;
    statistics::Scalar m_tcc_retry_bound_recovery_activations;
    statistics::Scalar m_tcc_retry_bound_recovery_acquisitions;
    statistics::Scalar m_tcc_retry_bound_recovery_acquire_stalls;
    statistics::Scalar m_tcc_retry_bound_recovery_commits;
    statistics::Scalar m_tcc_retry_bound_recovery_aborts;
    statistics::Scalar m_tcc_retry_bound_recovery_post_acquire_aborts;
    statistics::Scalar m_tcc_retry_recovery_pretoken_cycles;
    statistics::Scalar m_tcc_max_retry_recovery_pretoken_cycles;
    statistics::Scalar m_tcc_retry_recovery_token_wait_cycles;
    statistics::Scalar m_tcc_max_retry_recovery_token_wait_cycles;
    statistics::Scalar m_tcc_retry_recovery_execution_cycles;
    statistics::Scalar m_tcc_max_retry_recovery_execution_cycles;
    statistics::Scalar m_tcc_retry_recovery_commit_cycles;
    statistics::Scalar m_tcc_max_retry_recovery_commit_cycles;
    statistics::Scalar m_tcc_retry_recovery_total_cycles;
    statistics::Scalar m_tcc_max_retry_recovery_total_cycles;
    statistics::Scalar m_tcc_retry_recovery_timing_samples;
    statistics::Scalar m_tcc_retry_recovery_timing_abort_exclusions;
    statistics::Scalar m_tcc_retry_recovery_no_early_token_exclusions;
    statistics::Scalar m_tcc_retry_recovery_phase_accounting_checks;
    statistics::Scalar m_tcc_retry_recovery_phase_accounting_violations;
    statistics::Scalar m_tcc_configured_recovery_pretoken_bound_cycles;
    statistics::Scalar m_tcc_configured_recovery_token_wait_bound_cycles;
    statistics::Scalar m_tcc_configured_recovery_execution_bound_cycles;
    statistics::Scalar m_tcc_configured_recovery_commit_bound_cycles;
    statistics::Scalar m_tcc_configured_recovery_total_bound_cycles;
    statistics::Scalar m_tcc_retry_recovery_phase_bound_checks;
    statistics::Scalar m_tcc_retry_recovery_phase_bound_violations;
    statistics::Scalar m_tcc_retry_recovery_pretoken_bound_violations;
    statistics::Scalar m_tcc_retry_recovery_token_wait_bound_violations;
    statistics::Scalar m_tcc_retry_recovery_execution_bound_violations;
    statistics::Scalar m_tcc_retry_recovery_commit_bound_violations;
    statistics::Scalar m_tcc_retry_recovery_total_bound_checks;
    statistics::Scalar m_tcc_retry_recovery_total_bound_violations;
    statistics::Scalar m_tcc_configured_logical_attempt_bound_cycles;
    statistics::Scalar m_tcc_configured_logical_terminal_posttoken_bound_cycles;
    statistics::Scalar m_tcc_logical_attempt_bound_compositions;
    statistics::Scalar m_tcc_configured_logical_retry_gap_bound_cycles;
    statistics::Scalar m_tcc_configured_ifetch_response_bound_cycles;
    statistics::Scalar m_tcc_configured_data_response_bound_cycles;
    statistics::Scalar m_tcc_configured_logical_response_bound_cycles;
    statistics::Scalar m_tcc_logical_response_samples;
    statistics::Scalar m_tcc_logical_response_recovery_samples;
    statistics::Scalar m_tcc_logical_response_ordinary_samples;
    statistics::Scalar m_tcc_logical_response_censored;
    statistics::Scalar m_tcc_logical_response_retry_bound_exclusions;
    statistics::Scalar m_tcc_logical_response_recovery_abort_exclusions;
    statistics::Scalar m_tcc_logical_response_cycles;
    statistics::Scalar m_tcc_max_logical_response_cycles;
    statistics::Scalar m_tcc_logical_attempt_cycles;
    statistics::Scalar m_tcc_max_logical_attempt_cycles;
    statistics::Scalar m_tcc_logical_attempt_bound_checks;
    statistics::Scalar m_tcc_logical_attempt_bound_violations;
    statistics::Scalar m_tcc_configured_logical_execution_bound_cycles;
    statistics::Scalar m_tcc_logical_execution_deadline_arms;
    statistics::Scalar m_tcc_logical_execution_deadline_met_commits;
    statistics::Scalar m_tcc_logical_execution_deadline_cancellations;
    statistics::Scalar m_tcc_logical_execution_deadline_aborts;
    statistics::Scalar m_tcc_logical_execution_deadline_event_aborts;
    statistics::Scalar m_tcc_logical_execution_deadline_synchronous_aborts;
    statistics::Scalar m_tcc_logical_execution_deadline_stale_events;
    statistics::Scalar m_tcc_logical_execution_deadline_recovery_exclusions;
    statistics::Scalar m_tcc_max_logical_execution_deadline_abort_cycles;
    statistics::Scalar m_tcc_configured_logical_terminal_pretoken_bound_cycles;
    statistics::Scalar m_tcc_logical_terminal_pretoken_deadline_arms;
    statistics::Scalar m_tcc_logical_terminal_pretoken_deadline_met_grants;
    statistics::Scalar m_tcc_logical_terminal_pretoken_deadline_cancellations;
    statistics::Scalar m_tcc_logical_terminal_pretoken_deadline_aborts;
    statistics::Scalar m_tcc_logical_terminal_pretoken_deadline_event_aborts;
    statistics::Scalar
        m_tcc_logical_terminal_pretoken_deadline_synchronous_aborts;
    statistics::Scalar m_tcc_logical_terminal_pretoken_deadline_stale_events;
    statistics::Scalar
        m_tcc_logical_terminal_pretoken_deadline_recovery_exclusions;
    statistics::Scalar
        m_tcc_logical_terminal_pretoken_deadline_preacquired_exclusions;
    statistics::Scalar
        m_tcc_max_logical_terminal_pretoken_deadline_abort_cycles;
    statistics::Scalar m_tcc_logical_attempt_phase_samples;
    statistics::Scalar m_tcc_logical_attempt_execution_cycles;
    statistics::Scalar m_tcc_max_logical_attempt_execution_cycles;
    statistics::Scalar m_tcc_logical_attempt_terminal_cycles;
    statistics::Scalar m_tcc_max_logical_attempt_terminal_cycles;
    statistics::Scalar m_tcc_logical_attempt_terminal_pretoken_cycles;
    statistics::Scalar m_tcc_max_logical_attempt_terminal_pretoken_cycles;
    statistics::Scalar m_tcc_logical_attempt_terminal_posttoken_cycles;
    statistics::Scalar m_tcc_max_logical_attempt_terminal_posttoken_cycles;
    statistics::Scalar m_tcc_logical_attempt_terminal_split_checks;
    statistics::Scalar m_tcc_logical_attempt_terminal_split_violations;
    statistics::Scalar m_tcc_logical_attempt_posttoken_bound_checks;
    statistics::Scalar m_tcc_logical_attempt_posttoken_bound_violations;
    statistics::Scalar m_tcc_logical_attempt_posttoken_bound_overflow_exclusions;
    statistics::Scalar m_tcc_logical_attempt_phase_accounting_checks;
    statistics::Scalar m_tcc_logical_attempt_phase_accounting_violations;
    statistics::Scalar m_tcc_logical_attempt_commit_terminals;
    statistics::Scalar m_tcc_logical_attempt_abort_before_commit;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_conflict;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_outstanding;
    statistics::Scalar m_tcc_logical_attempt_blocked_in_execution;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_timestamp;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_conflict_deferral;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_retry_priority;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_arbitration;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_data_source;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_packet_network;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_deadline_other;
    statistics::Scalar m_tcc_logical_attempt_blocked_by_terminal_other;
    statistics::Scalar m_tcc_max_logical_attempt_terminal_blocker_class;
    statistics::Scalar
        m_tcc_max_logical_attempt_terminal_blocker_context_plus_one;
    statistics::Scalar m_tcc_max_logical_attempt_terminal_blocker_transaction;
    statistics::Scalar m_tcc_logical_retry_gap_cycles;
    statistics::Scalar m_tcc_max_logical_retry_gap_cycles;
    statistics::Scalar m_tcc_logical_retry_gap_bound_checks;
    statistics::Scalar m_tcc_logical_retry_gap_bound_violations;
    statistics::Scalar m_tcc_logical_retry_gap_deadline_arms;
    statistics::Scalar m_tcc_logical_retry_gap_deadline_met_restarts;
    statistics::Scalar m_tcc_logical_retry_gap_deadline_misses;
    statistics::Scalar m_tcc_logical_retry_gap_deadline_event_misses;
    statistics::Scalar m_tcc_logical_retry_gap_deadline_synchronous_misses;
    statistics::Scalar m_tcc_logical_retry_gap_deadline_stale_events;
    statistics::Scalar m_tcc_logical_retry_gap_backoff_clamps;
    statistics::Scalar m_tcc_logical_retry_gap_dispatch_cycles;
    statistics::Scalar m_tcc_max_logical_retry_gap_dispatch_cycles;
    statistics::Scalar m_tcc_logical_retry_gap_scheduled_cycles;
    statistics::Scalar m_tcc_max_logical_retry_gap_scheduled_cycles;
    statistics::Scalar m_tcc_logical_retry_gap_suspend_cycles;
    statistics::Scalar m_tcc_max_logical_retry_gap_suspend_cycles;
    statistics::Scalar m_tcc_logical_retry_gap_sequencer_wait_cycles;
    statistics::Scalar m_tcc_max_logical_retry_gap_sequencer_wait_cycles;
    statistics::Scalar m_tcc_logical_retry_gap_phase_accounting_checks;
    statistics::Scalar m_tcc_logical_retry_gap_phase_accounting_violations;
    statistics::Scalar m_tcc_retry_suspend_classification_checks;
    statistics::Scalar m_tcc_retry_suspend_classification_violations;
    statistics::Scalar m_tcc_retry_suspend_running_cycles;
    statistics::Scalar m_tcc_retry_suspend_fault_cycles;
    statistics::Scalar m_tcc_retry_suspend_translation_cycles;
    statistics::Scalar m_tcc_retry_suspend_icache_retry_cycles;
    statistics::Scalar m_tcc_retry_suspend_icache_response_cycles;
    statistics::Scalar m_tcc_retry_suspend_dcache_retry_cycles;
    statistics::Scalar m_tcc_retry_suspend_dcache_response_cycles;
    statistics::Scalar m_tcc_retry_suspend_idle_other_cycles;
    statistics::Scalar m_tcc_abort_ifetch_response_bound_checks;
    statistics::Scalar m_tcc_abort_ifetch_response_bound_violations;
    statistics::Scalar m_tcc_max_abort_ifetch_response_cycles;
    statistics::Scalar m_tcc_abort_data_response_bound_checks;
    statistics::Scalar m_tcc_abort_data_response_bound_violations;
    statistics::Scalar m_tcc_max_abort_data_response_cycles;
    statistics::Scalar m_tcc_abort_drain_uncovered_gaps;
    statistics::Scalar m_tcc_abort_drain_uncovered_cycles;
    statistics::Scalar m_tcc_test_retry_gap_delay_activations;
    statistics::Scalar m_tcc_logical_response_accounting_checks;
    statistics::Scalar m_tcc_logical_response_accounting_violations;
    statistics::Scalar m_tcc_logical_response_bound_checks;
    statistics::Scalar m_tcc_logical_response_bound_violations;
    statistics::Scalar m_tcc_fifo_e2e_bound_retry_recovery_exclusions;
    statistics::Scalar m_tcc_fifo_wcl_bound_retry_recovery_exclusions;
    statistics::Scalar m_tcc_token_hold_bound_retry_recovery_exclusions;
    statistics::Scalar m_tcc_execution_cycles;
    statistics::Scalar m_tcc_max_execution_cycles;
    statistics::Scalar m_tcc_execution_attempts;
    statistics::Scalar m_tcc_token_wait_cycles;
    statistics::Scalar m_tcc_max_token_wait_cycles;
    statistics::Scalar m_tcc_token_wait_transactions;
    statistics::Scalar m_tcc_token_hold_cycles;
    statistics::Scalar m_tcc_max_token_hold_cycles;
    statistics::Scalar m_tcc_token_hold_transactions;
    statistics::Scalar m_tcc_protected_token_deadline_arms;
    statistics::Scalar m_tcc_protected_token_deadline_completions;
    statistics::Scalar m_tcc_protected_token_deadline_cancellations;
    statistics::Scalar m_tcc_protected_token_deadline_stale_events;
    statistics::Scalar m_tcc_protected_service_phase_deadline_arms;
    statistics::Scalar m_tcc_protected_service_phase_deadline_completions;
    statistics::Scalar m_tcc_protected_service_phase_deadline_cancellations;
    statistics::Scalar m_tcc_protected_service_phase_deadline_stale_events;
    statistics::Scalar m_tcc_configured_token_hold_bound_cycles;
    statistics::Scalar m_tcc_token_hold_bound_checks;
    statistics::Scalar m_tcc_token_hold_bound_violations;
    statistics::Scalar m_tcc_token_hold_bound_overflow_exclusions;
    statistics::Scalar m_tcc_max_checked_token_hold_cycles;
    statistics::Scalar m_tcc_configured_packet_bound_cycles;
    statistics::Scalar m_tcc_configured_collect_bound_cycles;
    statistics::Scalar m_tcc_configured_install_bound_cycles;
    statistics::Scalar m_tcc_configured_l1_publish_bound_cycles;
    statistics::Scalar m_tcc_configured_publish_bound_cycles;
    statistics::Scalar m_tcc_configured_release_bound_cycles;
    statistics::Scalar m_tcc_configured_control_bound_cycles;
    statistics::Scalar m_tcc_token_hold_phase_bound_checks;
    statistics::Scalar m_tcc_token_hold_phase_bound_violations;
    statistics::Scalar m_tcc_max_checked_packet_cycles;
    statistics::Scalar m_tcc_max_checked_collect_cycles;
    statistics::Scalar m_tcc_max_checked_install_cycles;
    statistics::Scalar m_tcc_max_checked_l1_publish_cycles;
    statistics::Scalar m_tcc_max_checked_publish_cycles;
    statistics::Scalar m_tcc_max_checked_release_cycles;
    statistics::Scalar m_tcc_max_checked_control_cycles;
    statistics::Scalar m_tcc_fifo_enqueues;
    statistics::Scalar m_tcc_fifo_grants;
    statistics::Scalar m_tcc_fifo_cancellations;
    statistics::Scalar m_tcc_fifo_same_tick_reorders;
    statistics::Scalar m_tcc_fifo_requests_ahead;
    statistics::Scalar m_tcc_fifo_max_requests_ahead;
    statistics::Scalar m_tcc_fifo_queue_wait_cycles;
    statistics::Scalar m_tcc_fifo_max_queue_wait_cycles;
    statistics::Scalar m_tcc_fifo_release_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_max_release_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_release_to_grant_samples;
    statistics::Scalar m_tcc_configured_release_to_grant_bound_cycles;
    statistics::Scalar m_tcc_release_to_grant_bound_checks;
    statistics::Scalar m_tcc_release_to_grant_bound_violations;
    statistics::Scalar m_tcc_max_checked_release_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_handoff_bound_checks;
    statistics::Scalar m_tcc_fifo_handoff_bound_violations;
    statistics::Scalar m_tcc_max_checked_fifo_handoff_cycles;
    statistics::Scalar m_tcc_fifo_head_transfer_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_max_head_transfer_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_head_transfer_to_grant_samples;
    statistics::Scalar m_tcc_fifo_handoff_deadline_arms;
    statistics::Scalar m_tcc_fifo_handoff_deadline_met_grants;
    statistics::Scalar m_tcc_fifo_handoff_deadline_demotions;
    statistics::Scalar m_tcc_fifo_handoff_deadline_cancellations;
    statistics::Scalar m_tcc_fifo_handoff_deadline_aborts;
    statistics::Scalar m_tcc_fifo_handoff_deadline_event_aborts;
    statistics::Scalar m_tcc_fifo_handoff_deadline_synchronous_aborts;
    statistics::Scalar m_tcc_fifo_handoff_deadline_stale_events;
    statistics::Scalar m_tcc_fifo_handoff_deadline_head_transfer_arms;
    statistics::Scalar m_tcc_fifo_handoff_test_delay_activations;
    statistics::Scalar m_tcc_max_fifo_handoff_deadline_abort_cycles;
    statistics::Scalar m_tcc_configured_fifo_wcl_bound_cycles;
    statistics::Scalar m_tcc_fifo_wcl_bound_checks;
    statistics::Scalar m_tcc_fifo_wcl_bound_violations;
    statistics::Scalar m_tcc_fifo_wcl_bound_overflow_exclusions;
    statistics::Scalar m_tcc_fifo_wcl_bound_ordered_exclusions;
    statistics::Scalar m_tcc_max_checked_fifo_wcl_cycles;
    statistics::Scalar m_tcc_fifo_idle_head_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_max_idle_head_to_grant_cycles;
    statistics::Scalar m_tcc_fifo_idle_head_to_grant_samples;
    statistics::Scalar m_tcc_configured_idle_head_to_grant_bound_cycles;
    statistics::Scalar m_tcc_idle_head_to_grant_bound_checks;
    statistics::Scalar m_tcc_idle_head_to_grant_bound_violations;
    statistics::Scalar m_tcc_max_checked_idle_head_to_grant_cycles;
    statistics::Scalar m_tcc_idle_head_deadline_arms;
    statistics::Scalar m_tcc_idle_head_deadline_met_grants;
    statistics::Scalar m_tcc_idle_head_deadline_demotions;
    statistics::Scalar m_tcc_idle_head_deadline_cancellations;
    statistics::Scalar m_tcc_idle_head_deadline_aborts;
    statistics::Scalar m_tcc_idle_head_deadline_event_aborts;
    statistics::Scalar m_tcc_idle_head_deadline_synchronous_aborts;
    statistics::Scalar m_tcc_idle_head_deadline_stale_events;
    statistics::Scalar m_tcc_max_idle_head_deadline_abort_cycles;
    statistics::Scalar m_tcc_configured_fifo_e2e_bound_cycles;
    statistics::Scalar m_tcc_fifo_e2e_bound_checks;
    statistics::Scalar m_tcc_fifo_e2e_bound_violations;
    statistics::Scalar m_tcc_fifo_e2e_bound_overflow_exclusions;
    statistics::Scalar m_tcc_fifo_e2e_bound_ordered_exclusions;
    statistics::Scalar m_tcc_fifo_e2e_bound_abort_exclusions;
    statistics::Scalar m_tcc_fifo_e2e_bound_preadmission_exclusions;
    statistics::Scalar m_tcc_fifo_e2e_bound_test_gate_exclusions;
    statistics::Scalar m_tcc_fifo_e2e_bound_head_transfer_exclusions;
    statistics::Scalar m_tcc_max_checked_fifo_e2e_cycles;
    statistics::Scalar m_tcc_packet_wait_cycles;
    statistics::Scalar m_tcc_max_packet_wait_cycles;
    statistics::Scalar m_tcc_packet_wait_transactions;
    statistics::Scalar m_tcc_max_commit_data_wait_cycles;
    statistics::Scalar m_tcc_max_commit_publish_wait_cycles;
    statistics::Scalar m_tcc_max_commit_release_wait_cycles;
    statistics::Scalar m_tcc_aborted_transaction_cycles;
    statistics::Scalar m_tcc_max_aborted_transaction_cycles;
    statistics::Scalar m_tcc_token_blocker_observations;
    statistics::Scalar m_tcc_token_blocker_switches;
    statistics::Scalar m_tcc_unknown_token_blocker_observations;
    statistics::Scalar m_tcc_token_blocker_wait_cycles;
    statistics::Scalar m_tcc_max_token_blocker_wait_cycles;
    statistics::Scalar m_tcc_max_token_blocker_context;
    statistics::Scalar m_tcc_max_token_blocker_transaction;
    statistics::Histogram m_tcc_execution_cycle_distribution;
    statistics::Histogram m_tcc_token_wait_cycle_distribution;
    statistics::Histogram m_tcc_token_hold_cycle_distribution;
    statistics::Distribution m_tcc_fifo_requests_ahead_distribution;
    statistics::Histogram m_tcc_fifo_queue_wait_cycle_distribution;
    statistics::Histogram m_tcc_fifo_release_to_grant_distribution;
    statistics::Histogram m_tcc_packet_wait_cycle_distribution;
    statistics::Histogram m_tcc_commit_data_wait_distribution;
    statistics::Histogram m_tcc_commit_publish_wait_distribution;
    statistics::Histogram m_tcc_commit_release_wait_distribution;
    statistics::Histogram m_tcc_aborted_transaction_cycle_distribution;
    statistics::Histogram m_tcc_committed_transaction_cycles;
    statistics::Histogram m_tcc_committed_transaction_instructions;
    statistics::Histogram m_tcc_first_conflict_age_cycles;
    statistics::Histogram m_tcc_first_conflict_age_instructions;
    statistics::Histogram m_tcc_conflict_recovery_cycles;
    statistics::Histogram m_tcc_conflict_recovery_instructions;
    statistics::Histogram m_tcc_conflict_final_retry_cycles;
    statistics::Histogram m_tcc_conflict_final_retry_instructions;
    statistics::Histogram m_tcc_conflict_estimated_remaining_cycles;
    statistics::Histogram m_tcc_conflict_estimated_remaining_instructions;
    statistics::Histogram m_tcc_conflict_estimated_progress_percent;
    statistics::Scalar m_tcc_conflict_progress_recovered_samples;
    statistics::Scalar m_tcc_conflict_progress_repeated_aborts;
    statistics::Scalar m_tcc_conflict_progress_censored_samples;
    statistics::Scalar m_tcc_conflict_progress_proxy_clamps;
};

} // namespace ruby
} // namespace gem5

#endif // __MEM_RUBY_SYSTEM_TCCSEQUENCER_HH__

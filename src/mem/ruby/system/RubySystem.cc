/*
 * Copyright (c) 2019,2021 ARM Limited
 * All rights reserved.
 *
 * The license below extends only to copyright in the software and shall
 * not be construed as granting a license to any other intellectual
 * property including but not limited to intellectual property relating
 * to a hardware implementation of the functionality of the software
 * licensed hereunder.  You may use the software subject to the license
 * terms below provided that you ensure that this notice is replicated
 * unmodified and in its entirety in all distributions of the software,
 * modified or unmodified, in source code or in binary form.
 *
 * Copyright (c) 1999-2011 Mark D. Hill and David A. Wood
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met: redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer;
 * redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution;
 * neither the name of the copyright holders nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "mem/ruby/system/RubySystem.hh"

#include <fcntl.h>
#include <zlib.h>

#include <cstdio>
#include <algorithm>
#include <iterator>
#include <list>
#include <limits>

#include "base/compiler.hh"
#include "base/intmath.hh"
#include "base/statistics.hh"
#include "debug/RubyCacheTrace.hh"
#include "debug/RubySystem.hh"
#include "mem/ruby/common/Address.hh"
#include "mem/ruby/network/Network.hh"
#include "mem/ruby/system/DMASequencer.hh"
#include "mem/ruby/system/Sequencer.hh"
#include "mem/ruby/system/TCCSequencer.hh"
#include "mem/simple_mem.hh"
#include "sim/eventq.hh"
#include "sim/simulate.hh"
#include "sim/system.hh"

namespace gem5
{

namespace ruby
{

// To look forward to allowing multiple RubySystem instances, track the number
// of RubySystems that need to be warmed up on checkpoint restore.

RubySystem::RubySystem(const Params &p)
    : ClockedObject(p), m_access_backing_store(p.access_backing_store),
      m_cache_recorder(NULL)
{
    m_randomization = p.randomization;

    m_block_size_bytes = p.block_size_bytes;
    assert(isPowerOf2(m_block_size_bytes));
    m_block_size_bits = floorLog2(m_block_size_bytes);
    m_memory_size_bits = p.memory_size_bits;

    m_tcc_commit_owner = -1;
    m_tcc_network_hold_owner = -1;
    m_tcc_commit_sequence = 0;
    m_tcc_commit_overhead_cycles = p.tcc_commit_overhead_cycles;
    m_tcc_commit_bytes_per_cycle = p.tcc_commit_bytes_per_cycle;
    m_tm_enabled = p.tm_enabled;
    m_tcc_protocol_enabled = p.tcc_protocol_enabled;
    m_tcc_fair_commit_arbiter = p.tcc_fair_commit_arbiter;
    m_tcc_adaptive_commit_arbiter = p.tcc_adaptive_commit_arbiter;
    m_tcc_timestamp_commit_arbiter = p.tcc_timestamp_commit_arbiter;
    m_tcc_next_timestamp = 1;
    m_tcc_adaptive_enqueue_threshold = p.tcc_adaptive_enqueue_threshold;
    m_tcc_adaptive_min_contenders = p.tcc_adaptive_min_contenders;
    m_tcc_adaptive_activation_losses = p.tcc_adaptive_activation_losses;
    m_tcc_adaptive_bypass_limit = p.tcc_adaptive_bypass_limit;
    m_tcc_commit_ready_tick = 0;
    m_tcc_fifo_last_grant_valid = false;
    m_tcc_fifo_last_grant_enqueue_tick = 0;
    m_tcc_fifo_last_grant_context = 0;
    m_tcc_fifo_release_gap_active = false;
    m_tcc_fifo_release_tick = 0;
    m_tcc_fifo_release_gap_head = std::numeric_limits<uint32_t>::max();
    m_tcc_fifo_release_gap_from_token_release = false;
    m_tcc_fifo_release_gap_generation = 0;
    m_tcc_fifo_test_delay_consumed = false;
    m_tcc_fifo_test_delay_active = false;
    m_tcc_fifo_test_delay_ready_tick = 0;
    m_tcc_adaptive_head_bypasses = 0;
    m_tcc_adaptive_loss_burst = 0;
    m_tcc_adaptive_active = false;
    m_tcc_adaptive_token_contended = false;
    m_tcc_last_grant_context = 0;
    m_tcc_last_grant_was_bypass = false;
    fatal_if(m_tcc_commit_bytes_per_cycle == 0,
             "TCC commit bandwidth must be non-zero");
    const unsigned enabled_arbiters =
        static_cast<unsigned>(m_tcc_fair_commit_arbiter) +
        static_cast<unsigned>(m_tcc_adaptive_commit_arbiter) +
        static_cast<unsigned>(m_tcc_timestamp_commit_arbiter);
    fatal_if(enabled_arbiters > 1,
             "FIFO, adaptive, and timestamp TCC arbiters are mutually exclusive");

    // Resize to the size of different machine types
    m_abstract_controls.resize(MachineType_NUM);

    // Collate the statistics before they are printed.
    statistics::registerDumpCallback([this]() { collateStats(); });
    // Create the profiler
    m_profiler = new Profiler(p, this);
    m_phys_mem = p.phys_mem;
}

void
RubySystem::registerNetwork(Network* network_ptr)
{
    m_networks.emplace_back(network_ptr);
}

void
RubySystem::registerTCCSequencer(uint32_t id, TCCSequencer *sequencer)
{
    fatal_if(!sequencer, "Cannot register a null TCC sequencer");
    fatal_if(m_tcc_sequencers.count(id),
             "Duplicate TCC sequencer id %u", id);
    if (!m_tcc_sequencers.empty()) {
        const auto *reference = m_tcc_sequencers.begin()->second;
        fatal_if(reference->tccEnforceReleaseToGrantDeadline() !=
                     sequencer->tccEnforceReleaseToGrantDeadline() ||
                     reference->tccReleaseToGrantBoundCycles() !=
                     sequencer->tccReleaseToGrantBoundCycles() ||
                     reference->tccTestReleaseToGrantDelayCycles() !=
                     sequencer->tccTestReleaseToGrantDelayCycles() ||
                     reference->tccTestReleaseToGrantDelayOnce() !=
                     sequencer->tccTestReleaseToGrantDelayOnce(),
                 "All TCC sequencers must share FIFO G/deadline settings");
    }
    m_tcc_sequencers[id] = sequencer;
}

void
RubySystem::unregisterTCCSequencer(uint32_t id, TCCSequencer *sequencer)
{
    tccEndNetworkHold(id);
    tccCancelCommit(id);
    auto it = m_tcc_sequencers.find(id);
    if (it != m_tcc_sequencers.end() && it->second == sequencer)
        m_tcc_sequencers.erase(it);
}

TCCSequencer *
RubySystem::getTCCSequencer(uint32_t id) const
{
    auto it = m_tcc_sequencers.find(id);
    return it == m_tcc_sequencers.end() ? nullptr : it->second;
}

void
RubySystem::notifyTCCWaiters(uint32_t excluding_id)
{
    for (const auto &[id, sequencer] : m_tcc_sequencers) {
        if (id != excluding_id) {
            sequencer->tccRetryOverflowRequest();
            sequencer->tccNotifyCommitReady();
        }
    }
}

void
RubySystem::validateTCCCommitQueue() const
{
    fatal_if(m_tcc_commit_waiters.size() != m_tcc_commit_waiter_set.size(),
             "TCC commit queue and waiter set have different sizes");
    fatal_if(m_tcc_commit_waiters.size() > m_tcc_sequencers.size(),
             "TCC commit queue exceeds the number of registered contexts");
    fatal_if(m_tcc_fifo_release_gap_active &&
                 (!m_tcc_fair_commit_arbiter ||
                  m_tcc_commit_owner != -1 ||
                  m_tcc_commit_waiters.empty() ||
                  m_tcc_fifo_release_tick > curTick() ||
                  m_tcc_fifo_release_gap_head !=
                      m_tcc_commit_waiters.front().contextId),
             "TCC FIFO has an invalid backlogged release-to-grant timer");
    fatal_if(!m_tcc_fifo_release_gap_active &&
                 (m_tcc_fifo_release_tick != 0 ||
                  m_tcc_fifo_release_gap_head !=
                      std::numeric_limits<uint32_t>::max() ||
                  m_tcc_fifo_release_gap_from_token_release ||
                  m_tcc_fifo_test_delay_active ||
                  m_tcc_fifo_test_delay_ready_tick != 0),
             "TCC FIFO retained handoff metadata without an active gap");
    fatal_if(m_tcc_fifo_test_delay_active &&
                 (!m_tcc_fifo_release_gap_active ||
                  m_tcc_fifo_test_delay_ready_tick <
                      m_tcc_fifo_release_tick),
             "TCC FIFO has an invalid verification handoff delay");
    fatal_if(m_tcc_fair_commit_arbiter && m_tcc_commit_owner == -1 &&
                 !m_tcc_commit_waiters.empty() &&
                 (m_tcc_commit_waiters.front().idleHeadAdmission ==
                  m_tcc_fifo_release_gap_active),
             "TCC FIFO idle head must be covered by exactly one A/G epoch");
    if (m_tcc_fifo_release_gap_active) {
        auto *head = getTCCSequencer(m_tcc_fifo_release_gap_head);
        fatal_if(!head ||
                     (head->tccEnforceReleaseToGrantDeadline() &&
                      head->tccFifoRuntimeDeadlineEligible()) !=
                         head->tccFifoHandoffDeadlineArmed(),
                 "TCC FIFO global/local handoff deadline state disagrees");
    }

    std::set<uint32_t> seen;
    const TCCCommitWaiter *previous = nullptr;
    bool saw_idle_head_admission = false;
    for (const auto &waiter : m_tcc_commit_waiters) {
        fatal_if(!m_tcc_commit_waiter_set.count(waiter.contextId),
                 "TCC commit queue contains context %u absent from waiter set",
                 waiter.contextId);
        fatal_if(!seen.insert(waiter.contextId).second,
                 "TCC context %u appears twice in the commit queue",
                 waiter.contextId);
        if (waiter.idleHeadAdmission) {
            fatal_if(saw_idle_head_admission || previous ||
                         m_tcc_commit_owner != -1 ||
                         m_tcc_fifo_release_gap_active,
                     "TCC FIFO has invalid idle-head admission metadata");
            saw_idle_head_admission = true;
        }
        fatal_if(!m_tcc_sequencers.count(waiter.contextId),
                 "TCC commit queue contains unregistered context %u",
                 waiter.contextId);
        auto *waiter_sequencer = getTCCSequencer(waiter.contextId);
        fatal_if(waiter_sequencer->tccFifoHandoffDeadlineArmed() &&
                     (!m_tcc_fifo_release_gap_active ||
                      waiter.contextId != m_tcc_fifo_release_gap_head),
                 "TCC FIFO non-head context %u retained a handoff deadline",
                 waiter.contextId);
        if (m_tcc_fair_commit_arbiter && previous) {
            const bool out_of_order =
                waiter.enqueueTick < previous->enqueueTick ||
                (waiter.enqueueTick == previous->enqueueTick &&
                 waiter.contextId < previous->contextId);
            fatal_if(out_of_order,
                     "TCC FIFO is not ordered by enqueue tick and context id");
        }
        previous = &waiter;
    }
}

void
RubySystem::noteTCCFifoTokenRelease()
{
    if (!m_tcc_fair_commit_arbiter)
        return;
    fatal_if(m_tcc_fifo_release_gap_active,
             "TCC FIFO observed a second token release before the next grant");
    if (m_tcc_commit_waiters.empty()) {
        m_tcc_fifo_release_tick = 0;
        return;
    }
    startTCCFifoHandoffGap(true, curTick());
}

void
RubySystem::clearTCCFifoHandoffGap()
{
    if (!m_tcc_fifo_release_gap_active)
        return;
    fatal_if(m_tcc_fifo_release_gap_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC FIFO exhausted handoff-gap generations");
    m_tcc_fifo_release_gap_active = false;
    m_tcc_fifo_release_tick = 0;
    m_tcc_fifo_release_gap_head = std::numeric_limits<uint32_t>::max();
    m_tcc_fifo_release_gap_from_token_release = false;
    m_tcc_fifo_test_delay_active = false;
    m_tcc_fifo_test_delay_ready_tick = 0;
    ++m_tcc_fifo_release_gap_generation;
}

void
RubySystem::startTCCFifoHandoffGap(bool token_release, Tick start_tick)
{
    fatal_if(!m_tcc_fair_commit_arbiter || m_tcc_commit_owner != -1 ||
                 m_tcc_commit_waiters.empty() ||
                 m_tcc_fifo_release_gap_active || start_tick > curTick(),
             "TCC FIFO attempted to start an invalid handoff gap");
    fatal_if(m_tcc_fifo_release_gap_generation ==
                 std::numeric_limits<uint64_t>::max(),
             "TCC FIFO exhausted handoff-gap generations");

    const uint32_t head = m_tcc_commit_waiters.front().contextId;
    auto *sequencer = getTCCSequencer(head);
    fatal_if(!sequencer,
             "TCC FIFO handoff targets unregistered context %u", head);

    ++m_tcc_fifo_release_gap_generation;
    m_tcc_fifo_release_gap_active = true;
    m_tcc_fifo_release_tick = start_tick;
    m_tcc_fifo_release_gap_head = head;
    m_tcc_fifo_release_gap_from_token_release = token_release;
    sequencer->tccRecordFifoHandoffStart(start_tick, token_release);

    const uint64_t generation = m_tcc_fifo_release_gap_generation;
    if (sequencer->tccEnforceReleaseToGrantDeadline() &&
        sequencer->tccFifoRuntimeDeadlineEligible()) {
        const uint64_t bound =
            sequencer->tccReleaseToGrantBoundCycles();
        const Tick period = sequencer->tccClockPeriodTicks();
        const uint64_t deadline_cycles =
            static_cast<uint64_t>(bound) + 1;
        fatal_if(!period || deadline_cycles >
                     std::numeric_limits<Tick>::max() / period,
                 "TCC FIFO handoff deadline delay overflow");
        const Tick deadline_delay = deadline_cycles * period;
        fatal_if(start_tick >
                     std::numeric_limits<Tick>::max() - deadline_delay,
                 "TCC FIFO handoff deadline tick overflow");
        const Tick deadline_tick = start_tick + deadline_delay;
        schedule(new EventFunctionWrapper(
            [this, generation, head, start_tick] {
                if (!m_tcc_fifo_release_gap_active ||
                    generation != m_tcc_fifo_release_gap_generation ||
                    head != m_tcc_fifo_release_gap_head ||
                    start_tick != m_tcc_fifo_release_tick) {
                    auto *stale = getTCCSequencer(head);
                    if (stale)
                        stale->tccRecordFifoHandoffDeadlineStaleEvent();
                    return;
                }
                fatal_if(!expireTCCFifoHandoffDeadline(true),
                         "TCC FIFO handoff deadline fired before G+1");
            }, "TCC FIFO handoff deadline"), deadline_tick);
    }

    const unsigned delay =
        sequencer->tccTestReleaseToGrantDelayCycles();
    const bool inject_delay = delay &&
        (!sequencer->tccTestReleaseToGrantDelayOnce() ||
         !m_tcc_fifo_test_delay_consumed);
    if (inject_delay) {
        if (sequencer->tccTestReleaseToGrantDelayOnce())
            m_tcc_fifo_test_delay_consumed = true;
        m_tcc_fifo_test_delay_active = true;
        const Tick period = sequencer->tccClockPeriodTicks();
        fatal_if(!period || delay >
                     std::numeric_limits<Tick>::max() / period,
                 "TCC FIFO verification delay overflow");
        const Tick delay_ticks = static_cast<Tick>(delay) * period;
        fatal_if(start_tick >
                     std::numeric_limits<Tick>::max() - delay_ticks,
                 "TCC FIFO verification ready tick overflow");
        m_tcc_fifo_test_delay_ready_tick = start_tick + delay_ticks;
        sequencer->tccRecordFifoHandoffTestDelayActivation();
        const Tick ready_tick = m_tcc_fifo_test_delay_ready_tick;
        schedule(new EventFunctionWrapper(
            [this, generation, head, start_tick, ready_tick] {
                if (!m_tcc_fifo_release_gap_active ||
                    generation != m_tcc_fifo_release_gap_generation ||
                    head != m_tcc_fifo_release_gap_head ||
                    start_tick != m_tcc_fifo_release_tick ||
                    !m_tcc_fifo_test_delay_active ||
                    ready_tick != m_tcc_fifo_test_delay_ready_tick) {
                    return;
                }
                m_tcc_fifo_test_delay_active = false;
                m_tcc_fifo_test_delay_ready_tick = 0;
                notifyTCCWaiters(std::numeric_limits<uint32_t>::max());
            }, "TCC FIFO verification handoff delay"), ready_tick);
    }
}

void
RubySystem::reassignTCCFifoHandoffHead()
{
    fatal_if(!m_tcc_fifo_release_gap_active ||
                 m_tcc_commit_waiters.empty() ||
                 m_tcc_commit_owner != -1,
             "TCC FIFO attempted an invalid same-cycle handoff reassign");
    const Tick start_tick = m_tcc_fifo_release_tick;
    const bool token_release =
        m_tcc_fifo_release_gap_from_token_release;
    clearTCCFifoHandoffGap();
    startTCCFifoHandoffGap(token_release, start_tick);
}

bool
RubySystem::expireTCCFifoHandoffDeadline(bool asynchronous)
{
    if (!m_tcc_fifo_release_gap_active)
        return false;
    auto *sequencer = getTCCSequencer(m_tcc_fifo_release_gap_head);
    fatal_if(!sequencer,
             "TCC FIFO deadline targets an unregistered context");
    if (!sequencer->tccEnforceReleaseToGrantDeadline() ||
        !sequencer->tccFifoRuntimeDeadlineEligible())
        return false;
    const Tick start_tick = m_tcc_fifo_release_tick;
    const Tick period = sequencer->tccClockPeriodTicks();
    const uint64_t deadline_cycles =
        static_cast<uint64_t>(sequencer->tccReleaseToGrantBoundCycles()) + 1;
    fatal_if(!period || deadline_cycles >
                 std::numeric_limits<Tick>::max() / period,
             "TCC FIFO handoff deadline delay overflow");
    const Tick deadline_delay = deadline_cycles * period;
    fatal_if(start_tick >
                 std::numeric_limits<Tick>::max() - deadline_delay,
             "TCC FIFO handoff deadline tick overflow");
    if (curTick() < start_tick + deadline_delay)
        return false;

    clearTCCFifoHandoffGap();
    sequencer->tccAbortFifoHandoffDeadline(
        start_tick, asynchronous);
    return true;
}

uint64_t
RubySystem::tccVersion(Addr line_addr) const
{
    auto it = m_tcc_versions.find(line_addr);
    return it == m_tcc_versions.end() ? 0 : it->second;
}

void
RubySystem::tccBumpVersion(Addr line_addr)
{
    ++m_tcc_versions[line_addr];
}

void
RubySystem::tccRegisterSharer(Addr line_addr, uint32_t id)
{
    fatal_if(!m_tcc_sequencers.count(id),
             "Unknown TCC sharer context %u", id);
    m_tcc_sharers[line_addr].insert(id);
}

NetDest
RubySystem::tccCommitDestinations(
    Addr line_addr, uint32_t source_id, bool selective)
{
    NetDest destinations(this);
    if (!selective) {
        destinations.broadcast(MachineType_L1Cache);
        return destinations;
    }

    auto sharers = m_tcc_sharers.find(line_addr);
    if (sharers != m_tcc_sharers.end()) {
        for (uint32_t id : sharers->second) {
            if (id != source_id)
                destinations.add(MachineID(MachineType_L1Cache, id));
        }
        // Every listed remote cache will receive this invalidation.  The
        // writer invalidates its own copy locally before packet injection.
        m_tcc_sharers.erase(sharers);
    }
    return destinations;
}

uint64_t
RubySystem::tccAllocateTimestamp()
{
    fatal_if(m_tcc_next_timestamp == std::numeric_limits<uint64_t>::max(),
             "TCC transaction timestamp space exhausted");
    return m_tcc_next_timestamp++;
}

bool
RubySystem::tccTimestampCanCommit(uint32_t id) const
{
    auto *requester = getTCCSequencer(id);
    if (!requester || !requester->tmActive())
        return false;

    const uint64_t timestamp = requester->tmTimestamp();
    for (const auto &[other_id, sequencer] : m_tcc_sequencers) {
        if (other_id == id || !sequencer->tmTimestampBlocksCommit())
            continue;
        const uint64_t other_timestamp = sequencer->tmTimestamp();
        if (other_timestamp < timestamp ||
            (other_timestamp == timestamp && other_id < id)) {
            return false;
        }
    }
    return true;
}

void
RubySystem::tccTransactionStateChanged(uint32_t id)
{
    if (m_tcc_timestamp_commit_arbiter && m_tcc_commit_owner == -1)
        notifyTCCWaiters(id);
}

void
RubySystem::tccRegisterCommitRequest(uint32_t id)
{
    fatal_if(!m_tcc_fair_commit_arbiter,
             "Early TCC commit registration requires the fair FIFO arbiter");
    if (m_tcc_commit_owner == static_cast<int64_t>(id) ||
        m_tcc_commit_waiter_set.count(id)) {
        return;
    }

    auto *sequencer = getTCCSequencer(id);
    fatal_if(!sequencer,
             "TCC FIFO request from unregistered context %u", id);

    const Tick enqueue_tick = curTick();
    const Tick grant_ready_tick = clockEdge(Cycles(1));
    auto insert_at = m_tcc_commit_waiters.begin();
    while (insert_at != m_tcc_commit_waiters.end() &&
           (insert_at->enqueueTick < enqueue_tick ||
            (insert_at->enqueueTick == enqueue_tick &&
             insert_at->contextId < id))) {
        ++insert_at;
    }
    const bool replaces_handoff_head =
        m_tcc_fifo_release_gap_active &&
        insert_at == m_tcc_commit_waiters.begin();

    const uint64_t requests_ahead =
        std::distance(m_tcc_commit_waiters.begin(), insert_at) +
        (m_tcc_commit_owner == -1 ? 0 : 1);
    const bool idle_head_admission =
        m_tcc_commit_owner == -1 &&
        insert_at == m_tcc_commit_waiters.begin() &&
        !m_tcc_fifo_release_gap_active;
    for (auto shifted = insert_at;
         shifted != m_tcc_commit_waiters.end(); ++shifted) {
        auto *shifted_sequencer = getTCCSequencer(shifted->contextId);
        fatal_if(!shifted_sequencer,
                 "TCC FIFO contains unregistered context %u",
                 shifted->contextId);
        shifted->idleHeadAdmission = false;
        shifted_sequencer->tccRecordFifoShiftedBack();
    }

    m_tcc_commit_waiters.insert(
        insert_at,
        {id, enqueue_tick, grant_ready_tick, idle_head_admission});
    m_tcc_commit_waiter_set.insert(id);
    sequencer->tccRecordFifoEnqueue(
        requests_ahead, enqueue_tick, grant_ready_tick,
        idle_head_admission);
    if (replaces_handoff_head)
        reassignTCCFifoHandoffHead();
    validateTCCCommitQueue();

    // A registered arbiter samples all requests in cycle t and makes the
    // selected head eligible to prepare no earlier than cycle t+1.  Thus a
    // same-cycle lower context id cannot arrive after a higher id was already
    // allowed to snapshot or acquire the commit path.
    schedule(new EventFunctionWrapper(
        [this, grant_ready_tick] {
            if (m_tcc_fair_commit_arbiter &&
                m_tcc_commit_owner == -1 &&
                !m_tcc_commit_waiters.empty() &&
                m_tcc_commit_waiters.front().grantReadyTick <=
                    grant_ready_tick) {
                notifyTCCWaiters(std::numeric_limits<uint32_t>::max());
            }
        }, "TCC FIFO arbitration ready"), grant_ready_tick);
}

bool
RubySystem::tccCommitMayPrepare(uint32_t id) const
{
    if (!m_tcc_fair_commit_arbiter)
        return tccCommitDataStable(id);
    if (m_tcc_commit_owner == static_cast<int64_t>(id))
        return true;
    if (m_tcc_commit_owner != -1 || m_tcc_commit_waiters.empty() ||
        m_tcc_commit_waiters.front().contextId != id) {
        return false;
    }
    return curTick() >= m_tcc_commit_waiters.front().grantReadyTick;
}

bool
RubySystem::tccAcquireCommit(uint32_t id)
{
    m_tcc_last_grant_was_bypass = false;
    if (m_tcc_commit_owner == static_cast<int64_t>(id))
        return true;

    if (m_tcc_timestamp_commit_arbiter) {
        if (m_tcc_commit_owner != -1 || !tccTimestampCanCommit(id))
            return false;
        m_tcc_commit_owner = id;
        m_tcc_last_grant_context = id;
        return true;
    }

    if (m_tcc_fair_commit_arbiter) {
        tccRegisterCommitRequest(id);
        if (m_tcc_commit_owner != -1 ||
            m_tcc_commit_waiters.front().contextId != id ||
            curTick() < m_tcc_commit_waiters.front().grantReadyTick) {
            return false;
        }
        if (m_tcc_fifo_release_gap_active) {
            fatal_if(m_tcc_fifo_release_gap_head != id,
                     "TCC FIFO handoff head differs from grant candidate");
            if (expireTCCFifoHandoffDeadline(false))
                return false;
            if (m_tcc_fifo_test_delay_active &&
                curTick() < m_tcc_fifo_test_delay_ready_tick) {
                return false;
            }
        }

        const TCCCommitWaiter waiter = m_tcc_commit_waiters.front();
        const bool grant_regressed = m_tcc_fifo_last_grant_valid &&
            (waiter.enqueueTick < m_tcc_fifo_last_grant_enqueue_tick ||
             (waiter.enqueueTick == m_tcc_fifo_last_grant_enqueue_tick &&
              waiter.contextId < m_tcc_fifo_last_grant_context));
        fatal_if(grant_regressed,
                 "TCC FIFO grant order regressed for context %u", id);

        auto *sequencer = getTCCSequencer(id);
        fatal_if(!sequencer,
                 "TCC FIFO granted unregistered context %u", id);
        if (m_tcc_fifo_release_gap_active) {
            fatal_if(m_tcc_fifo_release_tick > curTick(),
                     "TCC FIFO release tick is later than its next grant");
            const Tick handoff_tick = m_tcc_fifo_release_tick;
            const bool token_release =
                m_tcc_fifo_release_gap_from_token_release;
            if (token_release) {
                sequencer->tccRecordFifoReleaseToGrant(handoff_tick);
            } else {
                sequencer->tccRecordFifoHeadTransferToGrant(
                    handoff_tick);
            }
            clearTCCFifoHandoffGap();
        }
        m_tcc_commit_waiters.pop_front();
        m_tcc_commit_waiter_set.erase(id);
        sequencer->tccRecordFifoGrant(
            waiter.enqueueTick, waiter.grantReadyTick,
            waiter.idleHeadAdmission);
        m_tcc_fifo_last_grant_valid = true;
        m_tcc_fifo_last_grant_enqueue_tick = waiter.enqueueTick;
        m_tcc_fifo_last_grant_context = waiter.contextId;
        m_tcc_commit_owner = id;
        m_tcc_last_grant_context = id;
        validateTCCCommitQueue();
        return true;
    }

    if (m_tcc_adaptive_commit_arbiter) {
        if (m_tcc_commit_waiter_set.count(id)) {
            if (m_tcc_commit_owner != -1 ||
                m_tcc_commit_waiters.front().contextId != id) {
                return false;
            }
            m_tcc_commit_waiters.pop_front();
            m_tcc_commit_waiter_set.erase(id);
            validateTCCCommitQueue();
            m_tcc_adaptive_losses.erase(id);
            m_tcc_adaptive_head_bypasses = 0;
            m_tcc_adaptive_token_contended = false;
            m_tcc_commit_owner = id;
            m_tcc_last_grant_context = id;
            return true;
        }

        if (m_tcc_commit_owner == -1 && m_tcc_commit_waiters.empty()) {
            m_tcc_adaptive_losses.erase(id);
            m_tcc_adaptive_token_contended = false;
            m_tcc_commit_owner = id;
            m_tcc_last_grant_context = id;
            return true;
        }

        if (m_tcc_commit_owner == -1 &&
            m_tcc_adaptive_head_bypasses < m_tcc_adaptive_bypass_limit) {
            ++m_tcc_adaptive_head_bypasses;
            m_tcc_adaptive_losses.erase(id);
            m_tcc_adaptive_token_contended = false;
            m_tcc_commit_owner = id;
            m_tcc_last_grant_context = id;
            m_tcc_last_grant_was_bypass = true;
            return true;
        }

        uint32_t &losses = m_tcc_adaptive_losses[id];
        ++losses;
        ++m_tcc_adaptive_loss_burst;
        m_tcc_adaptive_recent_losers.insert(id);
        m_tcc_adaptive_token_contended = true;
        if (m_tcc_adaptive_loss_burst >= m_tcc_adaptive_activation_losses &&
            m_tcc_adaptive_recent_losers.size() >=
                m_tcc_adaptive_min_contenders) {
            m_tcc_adaptive_active = true;
        }
        if (m_tcc_adaptive_active &&
            losses >= m_tcc_adaptive_enqueue_threshold &&
            !m_tcc_commit_waiter_set.count(id)) {
            m_tcc_commit_waiters.push_back(
                {id, curTick(), curTick(), false});
            m_tcc_commit_waiter_set.insert(id);
            validateTCCCommitQueue();
        }
        return false;
    }

    if (m_tcc_commit_owner != -1)
        return false;
    m_tcc_commit_owner = id;
    m_tcc_last_grant_context = id;
    return true;
}

int64_t
RubySystem::tccCommitBlocker(uint32_t id) const
{
    if (m_tcc_commit_owner != -1 &&
        m_tcc_commit_owner != static_cast<int64_t>(id)) {
        return m_tcc_commit_owner;
    }

    if ((m_tcc_fair_commit_arbiter || m_tcc_adaptive_commit_arbiter) &&
        !m_tcc_commit_waiters.empty() &&
        m_tcc_commit_waiters.front().contextId != id) {
        return m_tcc_commit_waiters.front().contextId;
    }

    if (!m_tcc_timestamp_commit_arbiter)
        return -1;

    auto *requester = getTCCSequencer(id);
    if (!requester || !requester->tmActive())
        return -1;

    int64_t blocker = -1;
    uint64_t blocker_timestamp = std::numeric_limits<uint64_t>::max();
    const uint64_t timestamp = requester->tmTimestamp();
    for (const auto &[other_id, sequencer] : m_tcc_sequencers) {
        if (other_id == id || !sequencer->tmTimestampBlocksCommit())
            continue;
        const uint64_t other_timestamp = sequencer->tmTimestamp();
        const bool older = other_timestamp < timestamp ||
            (other_timestamp == timestamp && other_id < id);
        if (older &&
            (blocker == -1 || other_timestamp < blocker_timestamp ||
             (other_timestamp == blocker_timestamp &&
              other_id < static_cast<uint32_t>(blocker)))) {
            blocker = other_id;
            blocker_timestamp = other_timestamp;
        }
    }
    return blocker;
}

bool
RubySystem::tccShouldDeferCommit(
    uint32_t id, Tick commit_attempt_tick,
    const std::set<Addr> &write_lines) const
{
    if (write_lines.empty())
        return false;

    for (const auto &[other_id, sequencer] : m_tcc_sequencers) {
        if (other_id == id || !sequencer->tmCommitWaiting() ||
            sequencer->tmCommitTokenAcquired()) {
            continue;
        }

        const Tick other_attempt = sequencer->tmCommitAttemptTick();
        const bool other_has_priority = other_attempt < commit_attempt_tick ||
            (other_attempt == commit_attempt_tick && other_id < id);
        if (other_has_priority &&
            sequencer->tccCommitReadyReadConflict(write_lines)) {
            return true;
        }
    }
    return false;
}

int64_t
RubySystem::tccRetryPriorityBlocker(
    uint32_t id, uint64_t conflict_aborts, Tick begin_tick,
    const std::set<Addr> &write_lines) const
{
    if (write_lines.empty())
        return -1;

    int64_t blocker = -1;
    uint64_t blocker_aborts = 0;
    Tick blocker_begin = 0;

    for (const auto &[other_id, sequencer] : m_tcc_sequencers) {
        if (other_id == id || sequencer->tmCommitTokenAcquired())
            continue;

        const uint64_t other_aborts =
            sequencer->tmConsecutiveConflictAborts();
        const Tick other_begin = sequencer->tmBeginTick();
        const bool other_has_priority = other_aborts > conflict_aborts ||
            (other_aborts == conflict_aborts && other_begin < begin_tick) ||
            (other_aborts == conflict_aborts && other_begin == begin_tick &&
             other_id < id);
        if (!other_has_priority ||
            !sequencer->tccRetryPriorityBlocks(write_lines))
            continue;

        const bool outranks_current = blocker == -1 ||
            other_aborts > blocker_aborts ||
            (other_aborts == blocker_aborts && other_begin < blocker_begin) ||
            (other_aborts == blocker_aborts && other_begin == blocker_begin &&
             other_id < static_cast<uint32_t>(blocker));
        if (outranks_current) {
            blocker = other_id;
            blocker_aborts = other_aborts;
            blocker_begin = other_begin;
        }
    }
    return blocker;
}

void
RubySystem::tccCancelCommit(uint32_t id)
{
    tccEndNetworkHold(id);
    bool availability_changed = false;
    if (m_tcc_commit_owner == static_cast<int64_t>(id)) {
        m_tcc_commit_owner = -1;
        m_tcc_commit_ready_tick = 0;
        noteTCCFifoTokenRelease();
        availability_changed = true;
    }
    m_tcc_adaptive_losses.erase(id);
    m_tcc_adaptive_recent_losers.erase(id);
    if (m_tcc_commit_waiter_set.erase(id)) {
        auto it = std::find_if(
            m_tcc_commit_waiters.begin(), m_tcc_commit_waiters.end(),
            [id](const TCCCommitWaiter &waiter) {
                return waiter.contextId == id;
            });
        fatal_if(it == m_tcc_commit_waiters.end(),
                 "TCC FIFO and waiter set are inconsistent");
        bool was_head = it == m_tcc_commit_waiters.begin();
        const bool owned_handoff_gap =
            m_tcc_fifo_release_gap_active &&
            m_tcc_fifo_release_gap_head == id;
        if (m_tcc_fair_commit_arbiter) {
            auto *sequencer = getTCCSequencer(id);
            fatal_if(!sequencer,
                     "TCC FIFO cancelled unregistered context %u", id);
            sequencer->tccRecordFifoCancel();
        }
        if (owned_handoff_gap)
            clearTCCFifoHandoffGap();
        m_tcc_commit_waiters.erase(it);
        if (m_tcc_fair_commit_arbiter && was_head &&
            m_tcc_commit_owner == -1 &&
            !m_tcc_commit_waiters.empty()) {
            fatal_if(m_tcc_fifo_release_gap_active,
                     "TCC FIFO retained a gap while transferring its head");
            startTCCFifoHandoffGap(false, curTick());
        }
        validateTCCCommitQueue();
        if (was_head) {
            m_tcc_adaptive_head_bypasses = 0;
            availability_changed = m_tcc_commit_owner == -1;
        }
    }
    if (m_tcc_adaptive_commit_arbiter && m_tcc_commit_waiters.empty() &&
        m_tcc_commit_owner == -1) {
        m_tcc_adaptive_active = false;
        m_tcc_adaptive_loss_burst = 0;
        m_tcc_adaptive_recent_losers.clear();
        m_tcc_adaptive_token_contended = false;
    }
    if (availability_changed)
        notifyTCCWaiters(id);
}

uint64_t
RubySystem::tccCommitPacketSerializationCycles(uint64_t packet_bytes) const
{
    const uint64_t transfer = packet_bytes / m_tcc_commit_bytes_per_cycle +
        (packet_bytes % m_tcc_commit_bytes_per_cycle != 0);
    fatal_if(transfer > std::numeric_limits<uint64_t>::max() -
                 m_tcc_commit_overhead_cycles,
             "TCC commit-packet serialization bound overflow");
    return m_tcc_commit_overhead_cycles + transfer;
}

bool
RubySystem::tccCommitPacketReady(uint32_t id, uint64_t packet_bytes)
{
    fatal_if(m_tcc_commit_owner != static_cast<int64_t>(id),
             "TCC context %u does not own the commit token", id);
    if (!m_tcc_commit_ready_tick) {
        m_tcc_commit_ready_tick = clockEdge(
            Cycles(tccCommitPacketSerializationCycles(packet_bytes)));
        const Tick ready_tick = m_tcc_commit_ready_tick;
        schedule(new EventFunctionWrapper(
            [this, id, ready_tick] {
                if (m_tcc_commit_owner == static_cast<int64_t>(id) &&
                    m_tcc_commit_ready_tick == ready_tick) {
                    auto *sequencer = getTCCSequencer(id);
                    if (sequencer)
                        sequencer->tccNotifyCommitReady();
                }
            }, "TCC commit packet ready"), ready_tick);
    }
    return curTick() >= m_tcc_commit_ready_tick;
}

void
RubySystem::tccReleaseCommit(uint32_t id, bool committed)
{
    fatal_if(m_tcc_commit_owner != static_cast<int64_t>(id),
             "TCC context %u released an unowned token", id);
    tccEndNetworkHold(id);
    if (committed)
        ++m_tcc_commit_sequence;
    m_tcc_commit_owner = -1;
    m_tcc_commit_ready_tick = 0;
    noteTCCFifoTokenRelease();
    if (m_tcc_adaptive_commit_arbiter && m_tcc_commit_waiters.empty()) {
        m_tcc_adaptive_active = false;
        m_tcc_adaptive_loss_burst = 0;
        m_tcc_adaptive_recent_losers.clear();
    }
    m_tcc_adaptive_token_contended = false;
    notifyTCCWaiters(id);
}

void
RubySystem::tccBeginNetworkHold(uint32_t id)
{
    fatal_if(m_tcc_commit_owner != static_cast<int64_t>(id),
             "TCC network hold requires commit permission: context %u", id);
    fatal_if(m_tcc_network_hold_owner != -1 &&
                 m_tcc_network_hold_owner != static_cast<int64_t>(id),
             "TCC network already held by another context");
    m_tcc_network_hold_owner = id;
}

void
RubySystem::tccEndNetworkHold(uint32_t id)
{
    if (m_tcc_network_hold_owner != static_cast<int64_t>(id))
        return;
    m_tcc_network_hold_owner = -1;
    for (const auto &[other_id, sequencer] : m_tcc_sequencers) {
        if (other_id != id)
            sequencer->tccRetryNetworkRequest();
    }
}

bool
RubySystem::tccNetworkHeldByOther(uint32_t id) const
{
    return m_tcc_network_hold_owner != -1 &&
           m_tcc_network_hold_owner != static_cast<int64_t>(id);
}

bool
RubySystem::tccNetworkQuiescent(uint32_t id) const
{
    fatal_if(m_tcc_network_hold_owner != static_cast<int64_t>(id),
             "TCC network quiescence checked without ownership");
    // The hold rejects data requests, not instruction fetches. A spinning
    // core can fetch continuously, so requiring every Sequencer to be fully
    // empty would starve the owner even after all data traffic has drained.
    for (const auto &[other_id, sequencer] : m_tcc_sequencers) {
        if (!sequencer->tccDataRequestsDrained())
            return false;
    }
    return true;
}

void
RubySystem::tccRegisterOrdered(uint64_t sequence, uint64_t phase)
{
    m_tcc_active_phases[sequence].insert(phase);
}

void
RubySystem::tccUnregisterOrdered(uint64_t sequence, uint64_t phase)
{
    auto seq = m_tcc_active_phases.find(sequence);
    fatal_if(seq == m_tcc_active_phases.end(),
             "Unknown ordered TCC sequence %llu",
             static_cast<unsigned long long>(sequence));
    auto item = seq->second.find(phase);
    fatal_if(item == seq->second.end(), "Unknown ordered TCC phase");
    seq->second.erase(item);
    if (seq->second.empty())
        m_tcc_active_phases.erase(seq);
    notifyTCCWaiters(std::numeric_limits<uint32_t>::max());
}

bool
RubySystem::tccOrderedCanCommit(uint64_t sequence, uint64_t phase) const
{
    auto seq = m_tcc_active_phases.find(sequence);
    return seq != m_tcc_active_phases.end() && !seq->second.empty() &&
           *seq->second.begin() == phase;
}

void
RubySystem::registerAbstractController(
    AbstractController* cntrl, std::unique_ptr<ProtocolInfo> cntl_protocol)
{
    m_abs_cntrl_vec.push_back(cntrl);

    MachineID id = cntrl->getMachineID();
    m_abstract_controls[id.getType()][id.getNum()] = cntrl;

    if (!protocolInfo) {
        protocolInfo = std::move(cntl_protocol);
    } else {
        fatal_if(
            protocolInfo->getName() != cntl_protocol->getName(),
            "All controllers in a system must use the same protocol. %s != %s",
            protocolInfo->getName().c_str(), cntl_protocol->getName().c_str()
        );
    }
}

void
RubySystem::registerMachineID(const MachineID& mach_id, Network* network)
{
    int network_id = -1;
    for (int idx = 0; idx < m_networks.size(); ++idx) {
        if (m_networks[idx].get() == network) {
            network_id = idx;
        }
    }

    fatal_if(network_id < 0, "Could not add MachineID %s. Network not found",
             MachineIDToString(mach_id).c_str());

    machineToNetwork.insert(std::make_pair(mach_id, network_id));
}

// This registers all requestor IDs in the system for functional reads. This
// should be called in init() since requestor IDs are obtained in a SimObject's
// constructor and there are functional reads/writes between init() and
// startup().
void
RubySystem::registerRequestorIDs()
{
    // Create the map for RequestorID to network node. This is done in init()
    // because all RequestorIDs must be obtained in the constructor and
    // AbstractControllers are registered in their constructor. This is done
    // in two steps: (1) Add all of the AbstractControllers. Since we don't
    // have a mapping of RequestorID to MachineID this is the easiest way to
    // filter out AbstractControllers from non-Ruby requestors. (2) Go through
    // the system's list of RequestorIDs and add missing RequestorIDs to
    // network 0 (the default).
    for (auto& cntrl : m_abs_cntrl_vec) {
        RequestorID id = cntrl->getRequestorId();
        MachineID mach_id = cntrl->getMachineID();

        // These are setup in Network constructor and should exist
        fatal_if(!machineToNetwork.count(mach_id),
                 "No machineID %s. Does not belong to a Ruby network?",
                 MachineIDToString(mach_id).c_str());

        auto network_id = machineToNetwork[mach_id];
        requestorToNetwork.insert(std::make_pair(id, network_id));

        // Create helper vectors for each network to iterate over.
        netCntrls[network_id].push_back(cntrl);
    }

    // Default all other requestor IDs to network 0
    for (auto id = 0; id < params().system->maxRequestors(); ++id) {
        if (!requestorToNetwork.count(id)) {
            requestorToNetwork.insert(std::make_pair(id, 0));
        }
    }
}

RubySystem::~RubySystem()
{
    delete m_profiler;
}

void
RubySystem::makeCacheRecorder(uint8_t *uncompressed_trace,
                              uint64_t cache_trace_size,
                              uint64_t block_size_bytes)
{
    std::vector<RubyPort*> ruby_port_map;
    RubyPort* ruby_port_ptr = NULL;

    for (int cntrl = 0; cntrl < m_abs_cntrl_vec.size(); cntrl++) {
        if (m_abs_cntrl_vec[cntrl]->getGPUCoalescer() != NULL) {
            ruby_port_map.push_back(
                    (RubyPort*)m_abs_cntrl_vec[cntrl]->getGPUCoalescer());
        } else {
            ruby_port_map.push_back(
                    (RubyPort*)m_abs_cntrl_vec[cntrl]->getCPUSequencer());
        }

        if (ruby_port_ptr == NULL) {
            ruby_port_ptr = ruby_port_map[cntrl];
        }
    }

    assert(ruby_port_ptr != NULL);

    for (int cntrl = 0; cntrl < m_abs_cntrl_vec.size(); cntrl++) {
        if (ruby_port_map[cntrl] == NULL) {
            ruby_port_map[cntrl] = ruby_port_ptr;
        } else {
            ruby_port_ptr = ruby_port_map[cntrl];
        }

    }

    // Remove the old CacheRecorder if it's still hanging about.
    if (m_cache_recorder != NULL) {
        delete m_cache_recorder;
    }

    // Create the CacheRecorder and record the cache trace
    m_cache_recorder = new CacheRecorder(uncompressed_trace, cache_trace_size,
                                         ruby_port_map, block_size_bytes,
                                         m_block_size_bytes);
}

void
RubySystem::memWriteback()
{
    m_cooldown_enabled = true;

    // Make the trace so we know what to write back.
    DPRINTF(RubyCacheTrace, "Recording Cache Trace\n");
    makeCacheRecorder(NULL, 0, getBlockSizeBytes());
    for (int cntrl = 0; cntrl < m_abs_cntrl_vec.size(); cntrl++) {
        m_abs_cntrl_vec[cntrl]->recordCacheTrace(cntrl, m_cache_recorder);
    }
    DPRINTF(RubyCacheTrace, "Cache Trace Complete\n");

    // If there is no dirty block, we don't need to flush the cache
    if (m_cache_recorder->getNumRecords() == 0)
    {
        m_cooldown_enabled = false;
        return;
    }

    // save the current tick value
    Tick curtick_original = curTick();
    DPRINTF(RubyCacheTrace, "Recording current tick %ld\n", curtick_original);

    // Deschedule all prior events on the event queue, but record the tick they
    // were scheduled at so they can be restored correctly later.
    std::list<std::pair<Event*, Tick> > original_events;
    while (!eventq->empty()) {
        Event *curr_head = eventq->getHead();
        if (curr_head->isAutoDelete()) {
            DPRINTF(RubyCacheTrace, "Event %s auto-deletes when descheduled,"
                    " not recording\n", curr_head->name());
        } else {
            original_events.push_back(
                    std::make_pair(curr_head, curr_head->when()));
        }
        eventq->deschedule(curr_head);
    }

    // Schedule an event to start cache cooldown
    DPRINTF(RubyCacheTrace, "Starting cache flush\n");
    enqueueRubyEvent(curTick());
    simulate();
    DPRINTF(RubyCacheTrace, "Cache flush complete\n");

    // Deschedule any events left on the event queue.
    while (!eventq->empty()) {
        eventq->deschedule(eventq->getHead());
    }

    // Restore curTick
    setCurTick(curtick_original);

    // Restore all events that were originally on the event queue.  This is
    // done after setting curTick back to its original value so that events do
    // not seem to be scheduled in the past.
    while (!original_events.empty()) {
        std::pair<Event*, Tick> event = original_events.back();
        eventq->schedule(event.first, event.second);
        original_events.pop_back();
    }

    // No longer flushing back to memory.
    m_cooldown_enabled = false;

    // There are several issues with continuing simulation after calling
    // memWriteback() at the moment, that stem from taking events off the
    // queue, simulating again, and then putting them back on, whilst
    // pretending that no time has passed.  One is that some events will have
    // been deleted, so can't be put back.  Another is that any object
    // recording the tick something happens may end up storing a tick in the
    // future.  A simple warning here alerts the user that things may not work
    // as expected.
    warn_once("Ruby memory writeback is experimental.  Continuing simulation "
              "afterwards may not always work as intended.");

    // Keep the cache recorder around so that we can dump the trace if a
    // checkpoint is immediately taken.
}

void
RubySystem::writeCompressedTrace(uint8_t *raw_data, std::string filename,
                                 uint64_t uncompressed_trace_size)
{
    // Create the checkpoint file for the memory
    std::string thefile = CheckpointIn::dir() + "/" + filename.c_str();

    int fd = creat(thefile.c_str(), 0664);
    if (fd < 0) {
        perror("creat");
        fatal("Can't open memory trace file '%s'\n", filename);
    }

    gzFile compressedMemory = gzdopen(fd, "wb");
    if (compressedMemory == NULL)
        fatal("Insufficient memory to allocate compression state for %s\n",
              filename);

    if (gzwrite(compressedMemory, raw_data, uncompressed_trace_size) !=
        uncompressed_trace_size) {
        fatal("Write failed on memory trace file '%s'\n", filename);
    }

    if (gzclose(compressedMemory)) {
        fatal("Close failed on memory trace file '%s'\n", filename);
    }
    delete[] raw_data;
}

void
RubySystem::serialize(CheckpointOut &cp) const
{
    // Store the cache-block size, so we are able to restore on systems
    // with a different cache-block size. CacheRecorder depends on the
    // correct cache-block size upon unserializing.
    uint64_t block_size_bytes = m_block_size_bytes;
    SERIALIZE_SCALAR(block_size_bytes);

    // Check that there's a valid trace to use.  If not, then memory won't
    // be up-to-date and the simulation will probably fail when restoring
    // from the checkpoint.
    if (m_cache_recorder == NULL) {
        fatal("Call memWriteback() before serialize() to create"
                "ruby trace");
    }

    // Aggregate the trace entries together into a single array
    uint8_t *raw_data = new uint8_t[4096];
    uint64_t cache_trace_size = m_cache_recorder->aggregateRecords(
                                                        &raw_data, 4096);
    std::string cache_trace_file = name() + ".cache.gz";
    writeCompressedTrace(raw_data, cache_trace_file, cache_trace_size);

    SERIALIZE_SCALAR(cache_trace_file);
    SERIALIZE_SCALAR(cache_trace_size);
}

void
RubySystem::drainResume()
{
    // Delete the cache recorder if it was created in memWriteback()
    // to checkpoint the current cache state.
    if (m_cache_recorder) {
        delete m_cache_recorder;
        m_cache_recorder = NULL;
    }
}

void
RubySystem::readCompressedTrace(std::string filename, uint8_t *&raw_data,
                                uint64_t &uncompressed_trace_size)
{
    // Read the trace file
    gzFile compressedTrace;

    // trace file
    int fd = open(filename.c_str(), O_RDONLY);
    if (fd < 0) {
        perror("open");
        fatal("Unable to open trace file %s", filename);
    }

    compressedTrace = gzdopen(fd, "rb");
    if (compressedTrace == NULL) {
        fatal("Insufficient memory to allocate compression state for %s\n",
              filename);
    }

    raw_data = new uint8_t[uncompressed_trace_size];
    if (gzread(compressedTrace, raw_data, uncompressed_trace_size) <
            uncompressed_trace_size) {
        fatal("Unable to read complete trace from file %s\n", filename);
    }

    if (gzclose(compressedTrace)) {
        fatal("Failed to close cache trace file '%s'\n", filename);
    }
}

void
RubySystem::unserialize(CheckpointIn &cp)
{
    uint8_t *uncompressed_trace = NULL;

    // This value should be set to the checkpoint-system's block-size.
    // Optional, as checkpoints without it can be run if the
    // checkpoint-system's block-size == current block-size.
    uint64_t block_size_bytes = getBlockSizeBytes();
    UNSERIALIZE_OPT_SCALAR(block_size_bytes);

    std::string cache_trace_file;
    uint64_t cache_trace_size = 0;

    UNSERIALIZE_SCALAR(cache_trace_file);
    UNSERIALIZE_SCALAR(cache_trace_size);
    cache_trace_file = cp.getCptDir() + "/" + cache_trace_file;

    readCompressedTrace(cache_trace_file, uncompressed_trace,
                        cache_trace_size);
    m_warmup_enabled = true;

    // Create the cache recorder that will hang around until startup.
    makeCacheRecorder(uncompressed_trace, cache_trace_size, block_size_bytes);
}

void
RubySystem::init()
{
    registerRequestorIDs();
}

void
RubySystem::startup()
{

    // Ruby restores state from a checkpoint by resetting the clock to 0 and
    // playing the requests that can possibly re-generate the cache state.
    // The clock value is set to the actual checkpointed value once all the
    // requests have been executed.
    //
    // This way of restoring state is pretty finicky. For example, if a
    // Ruby component reads time before the state has been restored, it would
    // cache this value and hence its clock would not be reset to 0, when
    // Ruby resets the global clock. This can potentially result in a
    // deadlock.
    //
    // The solution is that no Ruby component should read time before the
    // simulation starts. And then one also needs to hope that the time
    // Ruby finishes restoring the state is less than the time when the
    // state was checkpointed.

    if (m_warmup_enabled) {
        DPRINTF(RubyCacheTrace, "Starting ruby cache warmup\n");
        // save the current tick value
        Tick curtick_original = curTick();
        // save the event queue head
        Event* eventq_head = eventq->replaceHead(NULL);
        // save the exit event pointer
        GlobalSimLoopExitEvent *original_simulate_limit_event = nullptr;
        original_simulate_limit_event = simulate_limit_event;
        // set curTick to 0 and reset Ruby System's clock
        setCurTick(0);
        resetClock();

        // Schedule an event to start cache warmup
        enqueueRubyEvent(curTick());
        simulate();

        delete m_cache_recorder;
        m_cache_recorder = NULL;
        m_warmup_enabled = false;

        // Restore eventq head
        eventq->replaceHead(eventq_head);
        // Restore exit event pointer
        simulate_limit_event = original_simulate_limit_event;
        // Restore curTick and Ruby System's clock
        setCurTick(curtick_original);
        resetClock();
    }

    resetStats();
}

void
RubySystem::processRubyEvent()
{
    if (getWarmupEnabled()) {
        m_cache_recorder->enqueueNextFetchRequest();
    } else if (getCooldownEnabled()) {
        m_cache_recorder->enqueueNextFlushRequest();
    }
}

void
RubySystem::resetStats()
{
    m_start_cycle = curCycle();
    for (auto& network : m_networks) {
        network->resetStats();
    }
    ClockedObject::resetStats();
}

bool
RubySystem::functionalRead(PacketPtr pkt) {
    if (protocolInfo->getPartialFuncReads()) {
        return partialFunctionalRead(pkt);
    } else {
        return simpleFunctionalRead(pkt);
    }
}

bool
RubySystem::simpleFunctionalRead(PacketPtr pkt)
{
    Addr address(pkt->getAddr());
    Addr line_address = makeLineAddress(address, m_block_size_bits);

    AccessPermission access_perm = AccessPermission_NotPresent;

    DPRINTF(RubySystem, "Functional Read request for %#x\n", address);

    unsigned int num_ro = 0;
    unsigned int num_rw = 0;
    unsigned int num_busy = 0;
    unsigned int num_maybe_stale = 0;
    unsigned int num_backing_store = 0;
    unsigned int num_invalid = 0;

    // Only send functional requests within the same network.
    assert(requestorToNetwork.count(pkt->requestorId()));
    int request_net_id = requestorToNetwork[pkt->requestorId()];
    assert(netCntrls.count(request_net_id));

    AbstractController *ctrl_ro = nullptr;
    AbstractController *ctrl_rw = nullptr;
    AbstractController *ctrl_ms = nullptr;
    AbstractController *ctrl_backing_store = nullptr;

    // In this loop we count the number of controllers that have the given
    // address in read only, read write and busy states.
    for (auto& cntrl : netCntrls[request_net_id]) {
        access_perm = cntrl-> getAccessPermission(line_address);
        if (access_perm == AccessPermission_Read_Only){
            num_ro++;
            if (ctrl_ro == nullptr) ctrl_ro = cntrl;
        }
        else if (access_perm == AccessPermission_Read_Write){
            num_rw++;
            if (ctrl_rw == nullptr) ctrl_rw = cntrl;
        }
        else if (access_perm == AccessPermission_Busy)
            num_busy++;
        else if (access_perm == AccessPermission_Maybe_Stale) {
            int priority = cntrl->functionalReadPriority();
            if (priority >= 0) {
                if (ctrl_ms == nullptr) {
                    ctrl_ms = cntrl;
                } else {
                    int current_priority = ctrl_ms->functionalReadPriority();
                    if (ctrl_ms == nullptr || priority < current_priority) {
                        ctrl_ms = cntrl;
                    } else if (priority == current_priority) {
                        warn("More than one Abstract Controller with "
                             "Maybe_Stale permission and same priority (%d) "
                             "for addr: %#x on cacheline: %#x.", priority,
                             address, line_address);
                    }
                }
            }
            num_maybe_stale++;
        } else if (access_perm == AccessPermission_Backing_Store) {
            // See RubySlicc_Exports.sm for details, but Backing_Store is meant
            // to represent blocks in memory *for Broadcast/Snooping protocols*,
            // where memory has no idea whether it has an exclusive copy of data
            // or not.
            num_backing_store++;
            if (ctrl_backing_store == nullptr)
                ctrl_backing_store = cntrl;
        }
        else if (access_perm == AccessPermission_Invalid ||
                 access_perm == AccessPermission_NotPresent)
            num_invalid++;
    }

    // This if case is meant to capture what happens in a Broadcast/Snoop
    // protocol where the block does not exist in the cache hierarchy. You
    // only want to read from the Backing_Store memory if there is no copy in
    // the cache hierarchy, otherwise you want to try to read the RO or RW
    // copies existing in the cache hierarchy (covered by the else statement).
    // The reason is because the Backing_Store memory could easily be stale, if
    // there are copies floating around the cache hierarchy, so you want to read
    // it only if it's not in the cache hierarchy at all.
    int num_controllers = netCntrls[request_net_id].size();
    if (num_invalid == (num_controllers - 1) && num_backing_store == 1) {
        DPRINTF(RubySystem,
                "only copy in Backing_Store memory, read from it\n");
        ctrl_backing_store->functionalRead(line_address, pkt);
        return true;
    } else if (num_ro > 0 || num_rw >= 1) {
        if (num_rw > 1) {
            // We iterate over the vector of abstract controllers, and return
            // the first copy found. If we have more than one cache with block
            // in writable permission, the first one found would be returned.
            warn("More than one Abstract Controller with RW permission for "
                 "addr: %#x on cacheline: %#x.", address, line_address);
        }
        // In Broadcast/Snoop protocols, this covers if you know the block
        // exists somewhere in the caching hierarchy, then you want to read any
        // valid RO or RW block.  In directory protocols, same thing, you want
        // to read any valid readable copy of the block.
        DPRINTF(RubySystem, "num_maybe_stale=%d, num_busy = %d, num_ro = %d, "
                            "num_rw = %d\n",
                num_maybe_stale, num_busy, num_ro, num_rw);
        // Use the copy from the controller with read/write permission (if
        // any), otherwise use get the first read only found
        if (ctrl_rw) {
            ctrl_rw->functionalRead(line_address, pkt);
        } else {
            assert(ctrl_ro);
            ctrl_ro->functionalRead(line_address, pkt);
        }
        return true;
    } else if ((num_busy + num_maybe_stale) > 0) {
        // No controller has a valid copy of the block, but a transient or
        // stale state indicates a valid copy should be in transit in the
        // network or in a message buffer waiting to be handled
        DPRINTF(RubySystem, "Controllers functionalRead lookup "
                            "(num_maybe_stale=%d, num_busy = %d)\n",
                num_maybe_stale, num_busy);
        for (auto& cntrl : netCntrls[request_net_id]) {
            if (cntrl->functionalReadBuffers(pkt))
                return true;
        }
        DPRINTF(RubySystem, "Network functionalRead lookup "
                            "(num_maybe_stale=%d, num_busy = %d)\n",
                num_maybe_stale, num_busy);
        for (auto& network : m_networks) {
            if (network->functionalRead(pkt))
                return true;
        }
        if (ctrl_ms != nullptr) {
            // No copy in transit or buffered indicates that a block marked
            // as Maybe_Stale is actually up-to-date, just waiting an Ack or
            // similar type of message which carries no data.
            ctrl_ms->functionalRead(line_address, pkt);
            return true;
        }
    }

    return false;
}

bool
RubySystem::partialFunctionalRead(PacketPtr pkt)
{
    Addr address(pkt->getAddr());
    Addr line_address = makeLineAddress(address, m_block_size_bits);

    DPRINTF(RubySystem, "Functional Read request for %#x\n", address);

    std::vector<AbstractController*> ctrl_ro;
    std::vector<AbstractController*> ctrl_busy;
    std::vector<AbstractController*> ctrl_others;
    AbstractController *ctrl_rw = nullptr;
    AbstractController *ctrl_bs = nullptr;

    // Build lists of controllers that have line
    for (auto ctrl : m_abs_cntrl_vec) {
        switch(ctrl->getAccessPermission(line_address)) {
            case AccessPermission_Read_Only:
                ctrl_ro.push_back(ctrl);
                break;
            case AccessPermission_Busy:
                ctrl_busy.push_back(ctrl);
                break;
            case AccessPermission_Read_Write:
                assert(ctrl_rw == nullptr);
                ctrl_rw = ctrl;
                break;
            case AccessPermission_Backing_Store:
                assert(ctrl_bs == nullptr);
                ctrl_bs = ctrl;
                break;
            case AccessPermission_Backing_Store_Busy:
                assert(ctrl_bs == nullptr);
                ctrl_bs = ctrl;
                ctrl_busy.push_back(ctrl);
                break;
            default:
                ctrl_others.push_back(ctrl);
                break;
        }
    }

    DPRINTF(RubySystem, "num_ro=%d, num_busy=%d , has_rw=%d, "
                        "backing_store=%d\n",
                ctrl_ro.size(), ctrl_busy.size(),
                ctrl_rw != nullptr, ctrl_bs != nullptr);

    // Issue functional reads to all controllers found in a stable state
    // until we get a full copy of the line
    WriteMask bytes;
    bytes.setBlockSize(getBlockSizeBytes());
    if (ctrl_rw != nullptr) {
        ctrl_rw->functionalRead(line_address, pkt, bytes);
        // if a RW controllter has the full line that's all uptodate
        if (bytes.isFull())
            return true;
    }

    // Get data from RO and BS
    for (auto ctrl : ctrl_ro)
        ctrl->functionalRead(line_address, pkt, bytes);

    if (ctrl_bs)
        ctrl_bs->functionalRead(line_address, pkt, bytes);

    // if there is any busy controller or bytes still not set, then a partial
    // and/or dirty copy of the line might be in a message buffer or the
    // network
    if (!ctrl_busy.empty() || !bytes.isFull()) {
        DPRINTF(RubySystem, "Reading from remaining controllers, "
                            "buffers and networks\n");
        if (ctrl_rw != nullptr)
            ctrl_rw->functionalReadBuffers(pkt, bytes);
        for (auto ctrl : ctrl_ro)
            ctrl->functionalReadBuffers(pkt, bytes);
        if (ctrl_bs != nullptr)
            ctrl_bs->functionalReadBuffers(pkt, bytes);
        for (auto ctrl : ctrl_busy) {
            ctrl->functionalRead(line_address, pkt, bytes);
            ctrl->functionalReadBuffers(pkt, bytes);
        }
        for (auto& network : m_networks) {
            network->functionalRead(pkt, bytes);
        }
        for (auto ctrl : ctrl_others) {
            ctrl->functionalRead(line_address, pkt, bytes);
            ctrl->functionalReadBuffers(pkt, bytes);
        }
    }
    // we either got the full line or couldn't find anything at this point
    panic_if(!(bytes.isFull() || bytes.isEmpty()),
            "Inconsistent state on functional read for %#x %s\n",
            address, bytes);

    return bytes.isFull();
}

// The function searches through all the buffers that exist in different
// cache, directory and memory controllers, and in the network components
// and writes the data portion of those that hold the address specified
// in the packet.
bool
RubySystem::functionalWrite(PacketPtr pkt)
{
    Addr addr(pkt->getAddr());
    Addr line_addr = makeLineAddress(addr, m_block_size_bits);
    AccessPermission access_perm = AccessPermission_NotPresent;

    DPRINTF(RubySystem, "Functional Write request for %#x\n", addr);

    [[maybe_unused]] uint32_t num_functional_writes = 0;

    // Only send functional requests within the same network.
    assert(requestorToNetwork.count(pkt->requestorId()));
    int request_net_id = requestorToNetwork[pkt->requestorId()];
    assert(netCntrls.count(request_net_id));

    for (auto& cntrl : netCntrls[request_net_id]) {
        num_functional_writes += cntrl->functionalWriteBuffers(pkt);

        access_perm = cntrl->getAccessPermission(line_addr);
        if (access_perm != AccessPermission_Invalid &&
            access_perm != AccessPermission_NotPresent) {
            num_functional_writes +=
                cntrl->functionalWrite(line_addr, pkt);
        }

        // Also updates requests pending in any sequencer associated
        // with the controller
        if (cntrl->getCPUSequencer()) {
            num_functional_writes +=
                cntrl->getCPUSequencer()->functionalWrite(pkt);
        }
        if (cntrl->getDMASequencer()) {
            num_functional_writes +=
                cntrl->getDMASequencer()->functionalWrite(pkt);
        }
    }

    for (auto& network : m_networks) {
        num_functional_writes += network->functionalWrite(pkt);
    }
    DPRINTF(RubySystem, "Messages written = %u\n", num_functional_writes);

    return true;
}

} // namespace ruby
} // namespace gem5

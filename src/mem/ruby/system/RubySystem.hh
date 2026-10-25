/*
 * Copyright (c) 1999-2012 Mark D. Hill and David A. Wood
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

/*
 * Contains all of the various parts of the system we are simulating.
 * Performs allocation, deallocation, and setup of all the major
 * components of the system
 */

#ifndef __MEM_RUBY_SYSTEM_RUBYSYSTEM_HH__
#define __MEM_RUBY_SYSTEM_RUBYSYSTEM_HH__

#include <deque>
#include <map>
#include <set>
#include <unordered_map>

#include "base/callback.hh"
#include "base/output.hh"
#include "mem/packet.hh"
#include "mem/ruby/common/NetDest.hh"
#include "mem/ruby/profiler/Profiler.hh"
#include "mem/ruby/slicc_interface/AbstractController.hh"
#include "mem/ruby/slicc_interface/ProtocolInfo.hh"
#include "mem/ruby/system/CacheRecorder.hh"
#include "params/RubySystem.hh"
#include "sim/clocked_object.hh"

namespace gem5
{

namespace memory
{
class SimpleMemory;
} // namespace memory

namespace ruby
{

class Network;
class AbstractController;
class TCCSequencer;

class RubySystem : public ClockedObject
{
  public:
    PARAMS(RubySystem);
    RubySystem(const Params &p);
    ~RubySystem();

    // config accessors
    int getRandomization() { return m_randomization; }
    uint32_t getBlockSizeBytes() { return m_block_size_bytes; }
    uint32_t getBlockSizeBits() { return m_block_size_bits; }
    uint32_t getMemorySizeBits() { return m_memory_size_bits; }
    bool getWarmupEnabled() { return m_warmup_enabled; }
    bool getCooldownEnabled() { return m_cooldown_enabled; }

    memory::SimpleMemory *getPhysMem() { return m_phys_mem; }
    Cycles getStartCycle() { return m_start_cycle; }
    bool getAccessBackingStore() { return m_access_backing_store; }

    // Public Methods
    Profiler*
    getProfiler()
    {
        assert(m_profiler != NULL);
        return m_profiler;
    }

    void regStats() override {
        ClockedObject::regStats();
    }
    void collateStats() { m_profiler->collateStats(); }
    void resetStats() override;

    void memWriteback() override;
    void serialize(CheckpointOut &cp) const override;
    void unserialize(CheckpointIn &cp) override;
    void drainResume() override;
    void process();
    void init() override;
    void startup() override;
    bool functionalRead(Packet *ptr);
    bool functionalWrite(Packet *ptr);

    void registerNetwork(Network*);
    void registerAbstractController(
        AbstractController*, std::unique_ptr<ProtocolInfo>
    );
    void registerMachineID(const MachineID& mach_id, Network* network);
    void registerRequestorIDs();

    bool eventQueueEmpty() { return eventq->empty(); }
    void enqueueRubyEvent(Tick tick)
    {
        auto e = new EventFunctionWrapper(
            [this]{ processRubyEvent(); }, "RubyEvent");
        schedule(e, tick);
    }

    const ProtocolInfo& getProtocolInfo() { return *protocolInfo; }

    // Global TCC versioning and commit arbitration.  Transaction-local
    // read/write state remains in TCCSequencer.
    void registerTCCSequencer(uint32_t id, TCCSequencer *sequencer);
    void unregisterTCCSequencer(uint32_t id, TCCSequencer *sequencer);
    TCCSequencer *getTCCSequencer(uint32_t id) const;
    uint64_t tccVersion(Addr line_addr) const;
    void tccBumpVersion(Addr line_addr);
    void tccRegisterSharer(Addr line_addr, uint32_t context_id);
    NetDest tccCommitDestinations(
        Addr line_addr, uint32_t source_id, bool selective);
    size_t tccSequencerCount() const { return m_tcc_sequencers.size(); }
    uint64_t tccAllocateTimestamp();
    bool tccTimestampCanCommit(uint32_t context_id) const;
    void tccTransactionStateChanged(uint32_t context_id);
    void tccRegisterCommitRequest(uint32_t context_id);
    bool tccCommitMayPrepare(uint32_t context_id) const;
    bool tccAcquireCommit(uint32_t context_id);
    bool tccShouldDeferCommit(
        uint32_t context_id, Tick commit_attempt_tick,
        const std::set<Addr> &write_lines) const;
    int64_t tccRetryPriorityBlocker(
        uint32_t context_id, uint64_t conflict_aborts, Tick begin_tick,
        const std::set<Addr> &write_lines) const;
    int64_t tccCommitBlocker(uint32_t context_id) const;
    void tccCancelCommit(uint32_t context_id);
    uint64_t tccCommitPacketSerializationCycles(uint64_t packet_bytes) const;
    bool tccCommitPacketReady(uint32_t context_id, uint64_t packet_bytes);
    void tccReleaseCommit(uint32_t context_id, bool committed);
    void tccBeginNetworkHold(uint32_t context_id);
    void tccEndNetworkHold(uint32_t context_id);
    bool tccNetworkHeldByOther(uint32_t context_id) const;
    bool tccNetworkQuiescent(uint32_t context_id) const;
    void tccRegisterOrdered(uint64_t sequence, uint64_t phase);
    void tccUnregisterOrdered(uint64_t sequence, uint64_t phase);
    bool tccOrderedCanCommit(uint64_t sequence, uint64_t phase) const;
    uint64_t tccCommitSequence() const { return m_tcc_commit_sequence; }
    bool tccCommitDataStable(uint32_t context_id) const
    {
        return m_tcc_commit_owner == -1 ||
               m_tcc_commit_owner == static_cast<int64_t>(context_id);
    }
    bool tmEnabled() const { return m_tm_enabled; }
    bool tccProtocolEnabled() const { return m_tcc_protocol_enabled; }
    bool tccFairCommitArbiter() const { return m_tcc_fair_commit_arbiter; }
    bool tccAdaptiveCommitArbiter() const
    { return m_tcc_adaptive_commit_arbiter; }
    bool tccTimestampCommitArbiter() const
    { return m_tcc_timestamp_commit_arbiter; }
    bool tccCommitQueued(uint32_t id) const
    { return m_tcc_commit_waiter_set.count(id) != 0; }
    bool tccCommitOwnedBy(uint32_t id) const
    { return m_tcc_commit_owner == static_cast<int64_t>(id); }
    bool tccGrantWasBypass(uint32_t id) const
    { return m_tcc_last_grant_context == id && m_tcc_last_grant_was_bypass; }

  private:
    // Private copy constructor and assignment operator
    RubySystem(const RubySystem& obj);
    RubySystem& operator=(const RubySystem& obj);

    void makeCacheRecorder(uint8_t *uncompressed_trace,
                           uint64_t cache_trace_size,
                           uint64_t block_size_bytes);

    static void readCompressedTrace(std::string filename,
                                    uint8_t *&raw_data,
                                    uint64_t &uncompressed_trace_size);
    static void writeCompressedTrace(uint8_t *raw_data, std::string file,
                                     uint64_t uncompressed_trace_size);

    void processRubyEvent();
    void notifyTCCWaiters(uint32_t excluding_id);
    void validateTCCCommitQueue() const;
    void noteTCCFifoTokenRelease();
    void startTCCFifoHandoffGap(bool token_release, Tick start_tick);
    void clearTCCFifoHandoffGap();
    void reassignTCCFifoHandoffHead();
    bool expireTCCFifoHandoffDeadline(bool asynchronous);

    // Called from `functionalRead` depending on if the protocol needs
    // partial functional reads.
    bool simpleFunctionalRead(PacketPtr pkt);
    bool partialFunctionalRead(PacketPtr pkt);

  private:
    // configuration parameters
    bool m_randomization;
    uint32_t m_block_size_bytes;
    uint32_t m_block_size_bits;
    uint32_t m_memory_size_bits;

    bool m_warmup_enabled = false;
    bool m_cooldown_enabled = false;
    memory::SimpleMemory *m_phys_mem;
    const bool m_access_backing_store;

    //std::vector<Network *> m_networks;
    std::vector<std::unique_ptr<Network>> m_networks;
    std::vector<AbstractController *> m_abs_cntrl_vec;
    Cycles m_start_cycle;

    std::unordered_map<MachineID, unsigned> machineToNetwork;
    std::unordered_map<RequestorID, unsigned> requestorToNetwork;
    std::unordered_map<unsigned, std::vector<AbstractController*>> netCntrls;

    std::unique_ptr<ProtocolInfo> protocolInfo;

    std::map<uint32_t, TCCSequencer *> m_tcc_sequencers;
    std::map<Addr, uint64_t> m_tcc_versions;
    std::map<Addr, std::set<uint32_t>> m_tcc_sharers;
    int64_t m_tcc_commit_owner;
    int64_t m_tcc_network_hold_owner;
    uint64_t m_tcc_commit_sequence;
    uint32_t m_tcc_commit_overhead_cycles;
    uint32_t m_tcc_commit_bytes_per_cycle;
    bool m_tm_enabled;
    bool m_tcc_protocol_enabled;
    bool m_tcc_fair_commit_arbiter;
    bool m_tcc_adaptive_commit_arbiter;
    bool m_tcc_timestamp_commit_arbiter;
    uint64_t m_tcc_next_timestamp;
    uint32_t m_tcc_adaptive_enqueue_threshold;
    uint32_t m_tcc_adaptive_min_contenders;
    uint32_t m_tcc_adaptive_activation_losses;
    uint32_t m_tcc_adaptive_bypass_limit;
    Tick m_tcc_commit_ready_tick;
    struct TCCCommitWaiter
    {
        uint32_t contextId;
        Tick enqueueTick;
        Tick grantReadyTick;
        bool idleHeadAdmission;
    };
    std::deque<TCCCommitWaiter> m_tcc_commit_waiters;
    std::set<uint32_t> m_tcc_commit_waiter_set;
    bool m_tcc_fifo_last_grant_valid;
    Tick m_tcc_fifo_last_grant_enqueue_tick;
    uint32_t m_tcc_fifo_last_grant_context;
    bool m_tcc_fifo_release_gap_active;
    Tick m_tcc_fifo_release_tick;
    uint32_t m_tcc_fifo_release_gap_head;
    bool m_tcc_fifo_release_gap_from_token_release;
    uint64_t m_tcc_fifo_release_gap_generation;
    bool m_tcc_fifo_test_delay_consumed;
    bool m_tcc_fifo_test_delay_active;
    Tick m_tcc_fifo_test_delay_ready_tick;
    std::map<uint32_t, uint32_t> m_tcc_adaptive_losses;
    std::set<uint32_t> m_tcc_adaptive_recent_losers;
    uint32_t m_tcc_adaptive_head_bypasses;
    uint32_t m_tcc_adaptive_loss_burst;
    bool m_tcc_adaptive_active;
    bool m_tcc_adaptive_token_contended;
    uint32_t m_tcc_last_grant_context;
    bool m_tcc_last_grant_was_bypass;
    std::map<uint64_t, std::multiset<uint64_t>> m_tcc_active_phases;

  public:
    Profiler* m_profiler;
    CacheRecorder* m_cache_recorder;
    std::vector<std::map<uint32_t, AbstractController *> > m_abstract_controls;
    std::map<MachineType, uint32_t> m_num_controllers;

    // These are auto-generated by SLICC based on the built protocol.
    int MachineType_base_count(const MachineType& obj);
    int MachineType_base_number(const MachineType& obj);
};

} // namespace ruby
} // namespace gem5

#endif //__MEM_RUBY_SYSTEM_RUBYSYSTEM_HH__

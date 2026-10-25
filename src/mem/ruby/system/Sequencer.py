# Copyright (c) 2020 ARM Limited
# All rights reserved.
#
# The license below extends only to copyright in the software and shall
# not be construed as granting a license to any other intellectual
# property including but not limited to intellectual property relating
# to a hardware implementation of the functionality of the software
# licensed hereunder.  You may use the software subject to the license
# terms below provided that you ensure that this notice is replicated
# unmodified and in its entirety in all distributions of the software,
# modified or unmodified, in source code or in binary form.
#
# Copyright (c) 2009 Advanced Micro Devices, Inc.
# Copyright (c) 2020 ARM Limited
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met: redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer;
# redistributions in binary form must reproduce the above copyright
# notice, this list of conditions and the following disclaimer in the
# documentation and/or other materials provided with the distribution;
# neither the name of the copyright holders nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
# A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
# LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

from m5.objects.ClockedObject import ClockedObject
from m5.objects.RubyCache import RubyCache
from m5.objects.RubySystem import RubySystem
from m5.objects.System import System
from m5.params import *
from m5.proxy import *


class RubyPort(ClockedObject):
    type = "RubyPort"
    abstract = True
    cxx_header = "mem/ruby/system/RubyPort.hh"
    cxx_class = "gem5::ruby::RubyPort"

    version = Param.Int(0, "")

    in_ports = VectorResponsePort(
        "CPU side of this RubyPort/Sequencer. "
        "The CPU request ports should be connected to this. If a CPU "
        "has multiple ports (e.g., I/D ports) all of the ports for a "
        "single CPU can connect to one RubyPort."
    )

    interrupt_out_port = VectorRequestPort(
        "Port to connect to x86 interrupt "
        "controller to send the CPU requests from outside."
    )

    pio_request_port = RequestPort("Ruby pio request port")

    mem_request_port = RequestPort("Ruby mem request port")

    pio_response_port = ResponsePort("Ruby pio response port")

    using_ruby_tester = Param.Bool(False, "")
    no_retry_on_stall = Param.Bool(False, "")
    ruby_system = Param.RubySystem("Parent RubySystem object")
    system = Param.System(Parent.any, "system object")
    support_data_reqs = Param.Bool(True, "data cache requests supported")
    support_inst_reqs = Param.Bool(True, "inst cache requests supported")
    is_cpu_sequencer = Param.Bool(True, "connected to a cpu")


class RubyPortProxy(RubyPort):
    type = "RubyPortProxy"
    cxx_header = "mem/ruby/system/RubyPortProxy.hh"
    cxx_class = "gem5::ruby::RubyPortProxy"


class RubySequencer(RubyPort):
    type = "RubySequencer"
    cxx_class = "gem5::ruby::Sequencer"
    cxx_header = "mem/ruby/system/Sequencer.hh"

    dcache = Param.RubyCache("")

    max_outstanding_requests = Param.Int(
        16, "max requests (incl. prefetches) outstanding"
    )
    deadlock_threshold = Param.Cycles(
        500000,
        "max outstanding cycles for a request "
        "before deadlock/livelock declared",
    )
    garnet_standalone = Param.Bool(False, "")
    # id used by protocols that support multiple sequencers per controller
    # 99 is the dummy default value
    coreid = Param.Int(99, "CorePair core id")

    def connectCpuPorts(self, cpu):
        """
        Helper for connecting all cpu memory request output ports to this
        object's in_ports.
        This assumes the provided cpu object is an instance of BaseCPU. Non-cpu
        objects should use connectInstPort and connectDataPort.
        """
        import m5.objects

        assert isinstance(cpu, m5.objects.BaseCPU)
        # this connects all cpu mem-side ports to self.in_ports
        cpu.connectAllPorts(
            self.in_ports, self.in_ports, self.interrupt_out_port
        )

    def connectIOPorts(self, piobus):
        """
        Helper for connecting this object's IO request and response ports to
        the provided bus object. Usually a iobus object is used to wireup IO
        components in a full system simulation. Incoming/Outgoing IO requests
        do not go though the SLICC protocol so the iobus must be connected to
        the sequencer directly.
        """
        self.pio_request_port = piobus.cpu_side_ports
        self.mem_request_port = piobus.cpu_side_ports
        self.pio_response_port = piobus.mem_side_ports


class RubyHTMSequencer(RubySequencer):
    type = "RubyHTMSequencer"
    cxx_class = "gem5::ruby::HTMSequencer"
    cxx_header = "mem/ruby/system/HTMSequencer.hh"


class TCCSequencer(RubySequencer):
    type = "TCCSequencer"
    cxx_class = "gem5::ruby::TCCSequencer"
    cxx_header = "mem/ruby/system/TCCSequencer.hh"

    icache = Param.RubyCache("TCC instruction cache")
    tcc_write_buffer_bytes = Param.Unsigned(
        8192, "private speculative write-buffer capacity"
    )
    tcc_write_set_lines = Param.Unsigned(
        128,
        "distinct write-set lines before serialized overflow fallback",
    )
    tcc_commit_line_capacity = Param.Unsigned(
        1016,
        "maximum write-set lines that the directory collect phase can retain",
    )
    tcc_read_set_lines = Param.Unsigned(
        192, "hardware read-set line capacity"
    )
    tcc_continuous_transactions = Param.Bool(
        False, "automatically start the next transaction after commit"
    )
    tcc_conflict_backoff_base_cycles = Param.Unsigned(
        0, "base retry delay after a conflict abort; zero disables backoff"
    )
    tcc_conflict_backoff_max_cycles = Param.Unsigned(
        512, "maximum retry delay after consecutive conflict aborts"
    )
    tcc_conflict_backoff_core_skew_cycles = Param.Unsigned(
        0, "deterministic per-core skew added to an enabled retry delay"
    )
    tcc_eager_conflict_abort = Param.Bool(
        True, "restart immediately when a remote commit conflicts"
    )
    tcc_selective_commit_broadcast = Param.Bool(
        False, "send commit invalidations only to conservative cache sharers"
    )
    tcc_selective_commit_min_lines = Param.Unsigned(
        1, "minimum write-set lines before selective commit propagation"
    )
    tcc_event_driven_commit = Param.Bool(
        False, "suspend commit waiters until a relevant state change"
    )
    tcc_conflict_aware_commit_deferral = Param.Bool(
        False, "briefly defer for an earlier commit-ready conflicting reader"
    )
    tcc_conflict_aware_commit_max_cycles = Param.Unsigned(
        16, "maximum commit-ready reader deferral before forced progress"
    )
    tcc_retry_priority_deferral = Param.Bool(
        False, "briefly protect a repeatedly aborted conflicting transaction"
    )
    tcc_retry_priority_exclusive = Param.Bool(
        False,
        "temporarily defer every remote writer while a bounded retry is protected",
    )
    tcc_retry_priority_min_aborts = Param.Unsigned(
        2, "minimum consecutive aborts before retry-priority protection"
    )
    tcc_retry_priority_max_cycles = Param.Unsigned(
        64, "maximum retry-priority protection before forced progress"
    )
    tcc_retry_priority_progress_margin_instructions = Param.Unsigned(
        0, "instructions beyond the prior conflict point protected on retry"
    )
    tcc_retry_abort_bound_check = Param.Bool(
        False,
        "check restartable conflict plus deadline aborts per logical transaction",
    )
    tcc_bound_retry_aborts = Param.Unsigned(
        0,
        "maximum restartable aborts allowed in one logical transaction",
    )
    tcc_enforce_retry_abort_bound = Param.Bool(
        False,
        "serialize a retry before its first data access at the abort bound",
    )
    tcc_retry_recovery_timing_check = Param.Bool(
        False,
        "check four serialized-recovery phases against configured bounds",
    )
    tcc_bound_recovery_pretoken_cycles = Param.Unsigned(
        0, "TSTART-to-first-token-request recovery bound"
    )
    tcc_bound_recovery_token_wait_cycles = Param.Unsigned(
        0, "early-token arbitration recovery bound"
    )
    tcc_bound_recovery_execution_cycles = Param.Unsigned(
        0, "token-grant-to-first-TCOMMIT recovery bound"
    )
    tcc_bound_recovery_commit_cycles = Param.Unsigned(
        0, "first-TCOMMIT-to-terminal recovery bound"
    )
    tcc_logical_response_bound_check = Param.Bool(
        False,
        "check complete logical-transaction response time across retries",
    )
    tcc_bound_logical_attempt_cycles = Param.Unsigned(
        0, "TSTART-to-terminal bound for an ordinary transaction attempt"
    )
    tcc_bound_logical_retry_gap_cycles = Param.Unsigned(
        0, "restartable-abort-to-next-TSTART bound"
    )
    tcc_abort_drain_bound_check = Param.Bool(
        False,
        "check safe-suspension I-fetch and data-response drain intervals",
    )
    tcc_bound_ifetch_response_cycles = Param.Unsigned(
        0, "abort-time outstanding instruction-response drain bound"
    )
    tcc_bound_data_response_cycles = Param.Unsigned(
        0, "abort-time outstanding data-response drain bound"
    )
    tcc_compose_logical_attempt_bound = Param.Bool(
        False,
        "derive the ordinary-attempt bound from execution, reversible "
        "pre-token terminal, and protected post-token service bounds",
    )
    tcc_enforce_logical_execution_deadline = Param.Bool(
        False,
        "abort and retry an ordinary attempt whose TSTART-to-first-TCOMMIT "
        "execution phase exceeds its configured budget",
    )
    tcc_bound_logical_execution_cycles = Param.Unsigned(
        0, "ordinary TSTART-to-first-TCOMMIT execution budget"
    )
    tcc_enforce_logical_terminal_pretoken_deadline = Param.Bool(
        False,
        "abort and retry an ordinary attempt whose first-TCOMMIT-to-token "
        "reversible terminal phase exceeds its configured budget",
    )
    tcc_bound_logical_terminal_pretoken_cycles = Param.Unsigned(
        0, "ordinary first-TCOMMIT-to-token reversible terminal budget"
    )
    tcc_enforce_logical_retry_gap_deadline = Param.Bool(
        False,
        "clamp restart backoff and monitor the complete abort-to-TSTART "
        "interval against the logical retry-gap bound",
    )
    tcc_test_retry_gap_extra_delay_cycles = Param.Unsigned(
        0,
        "verification-only delay added after retry-backoff clamping to "
        "exercise the asynchronous retry-gap deadline monitor",
    )
    tcc_token_hold_bound_check = Param.Bool(
        False,
        "check successful non-overflow token holds against a configured "
        "static service bound",
    )
    tcc_fail_stop_protected_service_deadlines = Param.Bool(
        False,
        "stop simulation when an ordinary token hold or one of its packet, "
        "collect, publish, or release phases exceeds its service bound",
    )
    tcc_bound_collect_cycles_per_line = Param.Unsigned(
        0, "assumed worst-case collect service cycles per write-set line"
    )
    tcc_bound_install_cycles_per_line = Param.Unsigned(
        0, "assumed worst-case directory install cycles per write-set line"
    )
    tcc_bound_l1_ack_cycles_per_message = Param.Unsigned(
        0, "assumed worst-case L1 publication cycles per acknowledgement"
    )
    tcc_bound_release_cycles_per_line = Param.Unsigned(
        0, "assumed worst-case atomic release cycles per write-set line"
    )
    tcc_bound_control_cycles = Param.Unsigned(
        0, "fixed control margin included in the static token-hold bound"
    )
    tcc_fifo_wcl_bound_check = Param.Bool(
        False,
        "check FIFO service gaps and successful commit waits against static bounds",
    )
    tcc_bound_release_to_grant_cycles = Param.Unsigned(
        0, "assumed worst-case cycles from a backlogged release to next grant"
    )
    tcc_enforce_release_to_grant_deadline = Param.Bool(
        False,
        "abort and retry an eligible FIFO head that exceeds one "
        "release/head-transfer grant segment bound",
    )
    tcc_fifo_end_to_end_bound_check = Param.Bool(
        False,
        "check FIFO admission-to-terminal latency against an H/G/A bound",
    )
    tcc_bound_idle_head_to_grant_cycles = Param.Unsigned(
        0,
        "assumed worst-case cycles from idle-head FIFO admission to grant",
    )
    tcc_enforce_idle_head_to_grant_deadline = Param.Bool(
        False,
        "abort and retry an idle-head FIFO request that is not granted "
        "within the configured admission-to-grant bound",
    )
    tcc_bounded_commit_prepare = Param.Bool(
        False,
        "bound failed commit-data preparation attempts before abort/retry",
    )
    tcc_commit_prepare_retry_budget = Param.Unsigned(
        0,
        "failed commit-data preparation attempts tolerated per transaction",
    )
    tcc_test_pretoken_delay_cycles = Param.Unsigned(
        0,
        "verification-only delay after commit snapshot preparation and "
        "before token acquisition; zero disables the test gate",
    )
    tcc_test_pretoken_delay_once = Param.Bool(
        False,
        "apply the verification-only pre-token delay to only the first "
        "transaction attempt on each sequencer",
    )
    tcc_test_release_to_grant_delay_cycles = Param.Unsigned(
        0,
        "verification-only grant-not-before delay relative to a FIFO "
        "release/head-transfer epoch; zero disables the test gate",
    )
    tcc_test_release_to_grant_delay_once = Param.Bool(
        False,
        "apply the verification-only release-relative grant delay once "
        "globally per RubySystem",
    )


class DMASequencer(RubyPort):
    type = "DMASequencer"
    cxx_header = "mem/ruby/system/DMASequencer.hh"
    cxx_class = "gem5::ruby::DMASequencer"

    max_outstanding_requests = Param.Int(64, "max outstanding requests")

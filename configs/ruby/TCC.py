"""Ruby configuration for the independent TCC protocol on gem5 v25."""

import importlib
import math

import m5
from m5.defines import buildEnv
from m5.objects import *
from m5.util import panic

from .Ruby import create_directories, create_topology, send_evicts


class L1Cache(RubyCache):
    pass


def define_options(parser):
    parser.add_argument("--tcc-write-buffer-bytes", type=int, default=8192)
    parser.add_argument(
        "--tcc-write-set-lines", type=int, default=128,
        help=(
            "maximum distinct cache lines before serialized overflow "
            "fallback; non-overflow WCL analysis uses this as Wmax"
        ),
    )
    parser.add_argument("--tcc-read-set-lines", type=int, default=192)
    parser.add_argument(
        "--tcc-directory-tbes", type=int, default=1024,
        help=(
            "transient line entries per TCC directory; must exceed the "
            "largest supported commit write set plus request headroom"
        ),
    )
    parser.add_argument("--tcc-commit-overhead-cycles", type=int, default=4)
    parser.add_argument("--tcc-commit-bytes-per-cycle", type=int, default=16)
    parser.add_argument("--tcc-continuous-transactions", action="store_true")
    parser.add_argument(
        "--tcc-timestamp-commit-arbiter", action="store_true",
        help="commit in transaction-start timestamp order; retries keep age",
    )
    parser.add_argument(
        "--tcc-conflict-backoff-base-cycles", type=int, default=0,
        help="base retry delay after a conflict abort; zero disables backoff",
    )
    parser.add_argument(
        "--tcc-conflict-backoff-max-cycles", type=int, default=512,
        help="maximum retry delay after consecutive conflict aborts",
    )
    parser.add_argument(
        "--tcc-conflict-backoff-core-skew-cycles", type=int, default=0,
        help="deterministic per-core skew added to an enabled retry delay",
    )
    conflict_abort = parser.add_mutually_exclusive_group()
    conflict_abort.add_argument(
        "--tcc-eager-conflict-abort", dest="tcc_eager_conflict_abort",
        action="store_true", default=True,
        help="abort and restart immediately when a remote commit conflicts (default)",
    )
    conflict_abort.add_argument(
        "--tcc-deferred-conflict-abort", dest="tcc_eager_conflict_abort",
        action="store_false",
        help="legacy diagnostic mode; may violate opacity before commit",
    )
    parser.add_argument(
        "--tcc-selective-commit-broadcast", action="store_true",
        help="multicast commit lines only to conservative cache sharers",
    )
    parser.add_argument(
        "--tcc-selective-commit-min-lines", type=int, default=1,
        help="minimum write-set lines before selective commit propagation",
    )
    parser.add_argument(
        "--tcc-event-driven-commit", action="store_true",
        help="suspend commit waiters through collect, publish, and release",
    )
    parser.add_argument(
        "--tcc-strict-commit-boundary", action="store_true",
        help="make TCOMMIT an architectural blocking boundary through release",
    )
    parser.add_argument(
        "--tcc-conflict-aware-commit-deferral", action="store_true",
        help="defer for an earlier commit-ready conflicting reader",
    )
    parser.add_argument(
        "--tcc-conflict-aware-commit-max-cycles", type=int, default=16,
        help="maximum commit-ready reader deferral before allowing commit",
    )
    parser.add_argument(
        "--tcc-retry-priority-deferral", action="store_true",
        help="protect a repeatedly aborted conflicting retry",
    )
    parser.add_argument(
        "--tcc-retry-priority-exclusive", action="store_true",
        help=(
            "during bounded retry-priority protection, defer every remote "
            "writer instead of only writers already intersecting the read set"
        ),
    )
    parser.add_argument(
        "--tcc-retry-priority-min-aborts", type=int, default=2,
        help="minimum consecutive aborts before retry-priority protection",
    )
    parser.add_argument(
        "--tcc-retry-priority-max-cycles", type=int, default=64,
        help="maximum retry-priority writer deferral before forced progress",
    )
    parser.add_argument(
        "--tcc-retry-priority-progress-margin-instructions",
        type=int, default=0,
        help="instructions beyond the prior conflict point protected on retry",
    )
    parser.add_argument(
        "--tcc-retry-abort-bound-check", action="store_true",
        help=(
            "check conflict plus deadline aborts in one logical transaction "
            "against a configured retry bound"
        ),
    )
    parser.add_argument(
        "--tcc-bound-retry-aborts", type=int, default=0,
        help=(
            "maximum restartable conflict/deadline aborts allowed before a "
            "logical transaction exceeds its retry bound"
        ),
    )
    parser.add_argument(
        "--tcc-enforce-retry-abort-bound", action="store_true",
        help=(
            "after the configured abort count, acquire the global commit "
            "token before the retry performs its first data access"
        ),
    )
    parser.add_argument(
        "--tcc-retry-recovery-timing-check", action="store_true",
        help=(
            "check the four recovery phases and TSTART-to-terminal time "
            "against configured cycle bounds"
        ),
    )
    parser.add_argument(
        "--tcc-bound-recovery-pretoken-cycles", type=int, default=0,
        help="TSTART-to-first-token-request bound for a recovery attempt",
    )
    parser.add_argument(
        "--tcc-bound-recovery-token-wait-cycles", type=int, default=0,
        help="early-token arbitration wait bound for a recovery attempt",
    )
    parser.add_argument(
        "--tcc-bound-recovery-execution-cycles", type=int, default=0,
        help="token-grant-to-first-TCOMMIT bound for a recovery attempt",
    )
    parser.add_argument(
        "--tcc-bound-recovery-commit-cycles", type=int, default=0,
        help="first-TCOMMIT-to-terminal bound for a recovery attempt",
    )
    parser.add_argument(
        "--tcc-logical-response-bound-check", action="store_true",
        help=(
            "check first-TSTART-to-final-commit latency across bounded "
            "retries and the serialized recovery attempt"
        ),
    )
    parser.add_argument(
        "--tcc-bound-logical-attempt-cycles", type=int, default=0,
        help="TSTART-to-terminal bound for each ordinary transaction attempt",
    )
    parser.add_argument(
        "--tcc-bound-logical-retry-gap-cycles", type=int, default=0,
        help="restartable-abort-to-next-TSTART bound in a logical transaction",
    )
    parser.add_argument(
        "--tcc-abort-drain-bound-check", action="store_true",
        help=(
            "check safe-suspension instruction and data response drain "
            "intervals against separate configured bounds"
        ),
    )
    parser.add_argument(
        "--tcc-bound-ifetch-response-cycles", type=int, default=0,
        help="abort-time outstanding instruction-response drain bound",
    )
    parser.add_argument(
        "--tcc-bound-data-response-cycles", type=int, default=0,
        help="abort-time outstanding data-response drain bound",
    )
    parser.add_argument(
        "--tcc-compose-logical-attempt-bound", action="store_true",
        help=(
            "derive the ordinary-attempt bound from execution, reversible "
            "pre-token terminal, and protected post-token service bounds"
        ),
    )
    parser.add_argument(
        "--tcc-enforce-logical-execution-deadline", action="store_true",
        help=(
            "abort and retry an ordinary attempt when its TSTART-to-first-"
            "TCOMMIT execution phase exceeds the configured budget"
        ),
    )
    parser.add_argument(
        "--tcc-bound-logical-execution-cycles", type=int, default=0,
        help="ordinary TSTART-to-first-TCOMMIT execution budget",
    )
    parser.add_argument(
        "--tcc-enforce-logical-terminal-pretoken-deadline",
        action="store_true",
        help=(
            "abort and retry an ordinary attempt when its first-TCOMMIT-to-"
            "token reversible terminal phase exceeds the configured budget"
        ),
    )
    parser.add_argument(
        "--tcc-bound-logical-terminal-pretoken-cycles",
        type=int,
        default=0,
        help="ordinary first-TCOMMIT-to-token reversible terminal budget",
    )
    parser.add_argument(
        "--tcc-enforce-logical-retry-gap-deadline", action="store_true",
        help=(
            "clamp scheduled restart backoff to the configured logical "
            "retry-gap bound and monitor the complete abort-to-TSTART gap"
        ),
    )
    parser.add_argument(
        "--tcc-test-retry-gap-extra-delay-cycles", type=int, default=0,
        help=(
            "verification only: add delay after retry-backoff clamping to "
            "exercise the retry-gap deadline monitor"
        ),
    )
    parser.add_argument(
        "--tcc-token-hold-bound-check", action="store_true",
        help=(
            "check each successful non-overflow token hold against a static "
            "bound derived from the configured service assumptions"
        ),
    )
    parser.add_argument(
        "--tcc-fail-stop-protected-service-deadlines", action="store_true",
        help=(
            "stop simulation at the first ordinary token-hold or protected "
            "packet, collect, publish, or release service deadline miss"
        ),
    )
    parser.add_argument(
        "--tcc-isolated-commit-network", action="store_true",
        help=(
            "require the predictable commit transport profile: dedicated "
            "TCC request/ack vnets on a SimpleNetwork Crossbar with one "
            "physical channel per vnet"
        ),
    )
    parser.add_argument(
        "--tcc-protected-commit-memory", action="store_true",
        help=(
            "route commit installation through a dedicated fixed-priority "
            "directory-to-memory queue; requires the isolated commit "
            "network and a single fixed-latency SimpleMemory endpoint"
        ),
    )
    parser.add_argument(
        "--tcc-simple-memory-bandwidth", type=str, default="",
        help=(
            "optional SimpleMemory bandwidth override used by reproducible "
            "TCC memory-service contention experiments"
        ),
    )
    parser.add_argument(
        "--tcc-bound-collect-cycles-per-line", type=int, default=0,
        help="worst-case collect service assumption per write-set line",
    )
    parser.add_argument(
        "--tcc-bound-install-cycles-per-line", type=int, default=0,
        help="worst-case directory-install assumption per write-set line",
    )
    parser.add_argument(
        "--tcc-bound-l1-ack-cycles-per-message", type=int, default=0,
        help="worst-case L1 publication assumption per acknowledgement",
    )
    parser.add_argument(
        "--tcc-bound-release-cycles-per-line", type=int, default=0,
        help="worst-case atomic-release assumption per write-set line",
    )
    parser.add_argument(
        "--tcc-bound-control-cycles", type=int, default=0,
        help="fixed control margin included in the token-hold bound",
    )
    parser.add_argument(
        "--tcc-fifo-wcl-bound-check", action="store_true",
        help=(
            "check FIFO release-to-grant gaps and successful commit waits "
            "against static G and ready-service WCL bounds"
        ),
    )
    parser.add_argument(
        "--tcc-bound-release-to-grant-cycles", type=int, default=0,
        help="worst-case backlogged FIFO release-to-next-grant assumption",
    )
    parser.add_argument(
        "--tcc-enforce-release-to-grant-deadline", action="store_true",
        help=(
            "abort and retry an eligible FIFO head when one release or "
            "head-transfer grant segment exceeds the configured G bound"
        ),
    )
    parser.add_argument(
        "--tcc-fifo-end-to-end-bound-check", action="store_true",
        help=(
            "check FIFO admission-to-terminal latency against the static "
            "H/G/A bound"
        ),
    )
    parser.add_argument(
        "--tcc-bound-idle-head-to-grant-cycles", type=int, default=0,
        help="worst-case idle-head FIFO admission-to-grant assumption",
    )
    parser.add_argument(
        "--tcc-enforce-idle-head-to-grant-deadline", action="store_true",
        help=(
            "abort and retry an idle-head FIFO request if it is not granted "
            "within the configured admission-to-grant bound"
        ),
    )
    parser.add_argument(
        "--tcc-bounded-commit-prepare", action="store_true",
        help=(
            "abort and retry after a bounded number of failed commit-data "
            "preparation attempts"
        ),
    )
    parser.add_argument(
        "--tcc-commit-prepare-retry-budget", type=int, default=0,
        help=(
            "failed commit-data preparation attempts tolerated before "
            "abort; zero permits no failed attempt when bounding is enabled"
        ),
    )
    parser.add_argument(
        "--tcc-test-pretoken-delay-cycles", type=int, default=0,
        help=(
            "verification only: pause after preparing the commit snapshot "
            "and before acquiring the commit token"
        ),
    )
    parser.add_argument(
        "--tcc-test-pretoken-delay-once", action="store_true",
        help=(
            "verification only: inject the pre-token delay into only the "
            "first transaction attempt on each core"
        ),
    )
    parser.add_argument(
        "--tcc-test-release-to-grant-delay-cycles", type=int, default=0,
        help=(
            "verification-only grant-not-before delay measured from a "
            "FIFO release/head-transfer epoch"
        ),
    )
    parser.add_argument(
        "--tcc-test-release-to-grant-delay-once", action="store_true",
        help="apply the release-relative verification delay once globally",
    )
    parser.add_argument("--tcc-adaptive-enqueue-threshold", type=int, default=1)
    parser.add_argument("--tcc-adaptive-bypass-limit", type=int, default=0)
    parser.add_argument("--tcc-adaptive-min-contenders", type=int, default=2)
    parser.add_argument("--tcc-adaptive-activation-losses", type=int, default=2)


def create_system(
    options, full_system, system, dma_ports, bootmem, ruby_system, cpus
):
    protocol = buildEnv["PROTOCOL"]
    if protocol not in ("TCC", "TCC_OPT", "TCC_ADAPT"):
        panic("This script requires a TCC-family protocol.")
    if full_system or dma_ports:
        panic("The independent TCC protocol currently supports SE mode only.")
    # Collect retains one directory TBE per written line until atomic release.
    # Leave room for ordinary in-flight requests while a commit holds the token.
    directory_tbe_reserve = max(8, 2 * options.num_cpus)
    if options.tcc_directory_tbes <= directory_tbe_reserve:
        panic(
            "--tcc-directory-tbes must exceed the TCC request reserve "
            f"({directory_tbe_reserve} entries)"
        )
    commit_line_capacity = options.tcc_directory_tbes - directory_tbe_reserve
    if options.tcc_write_set_lines > commit_line_capacity:
        panic(
            "--tcc-write-set-lines exceeds the available TCC directory "
            "collect capacity; increase --tcc-directory-tbes"
        )
    if options.tcc_isolated_commit_network:
        if options.network != "simple":
            panic("TCC isolated commit transport requires --network=simple")
        if not options.simple_physical_channels:
            panic(
                "TCC isolated commit transport requires "
                "--simple-physical-channels"
            )
        if options.topology != "Crossbar":
            panic(
                "TCC isolated commit transport currently requires "
                "--topology=Crossbar"
            )
        if not options.tcc_fail_stop_protected_service_deadlines:
            panic(
                "TCC isolated commit transport requires protected service "
                "fail-stop deadlines"
            )
    if options.tcc_protected_commit_memory:
        if not options.tcc_isolated_commit_network:
            panic(
                "TCC protected commit memory requires "
                "--tcc-isolated-commit-network"
            )
        if options.mem_type != "SimpleMemory":
            panic(
                "TCC protected commit memory requires "
                "--mem-type=SimpleMemory"
            )
        if options.num_dirs != 1:
            panic("TCC protected commit memory currently requires --num-dirs=1")
        if len(system.mem_ranges) != 1:
            panic(
                "TCC protected commit memory currently requires one "
                "contiguous system memory range"
            )
    if options.tcc_simple_memory_bandwidth and options.mem_type != "SimpleMemory":
        panic("--tcc-simple-memory-bandwidth requires --mem-type=SimpleMemory")

    # Shared memory is authoritative. Transactional stores stay private in the
    # TCC sequencer and successful commits publish through TCC_COMMIT packets.
    options.access_backing_store = True

    objects = importlib.import_module("m5.objects")
    L1Controller = getattr(objects, f"{protocol}_L1Cache_Controller")

    cpu_sequencers = []
    l1_cntrl_nodes = []
    block_size_bits = int(math.log(options.cacheline_size, 2))

    for i in range(options.num_cpus):
        l1i_cache = L1Cache(
            size=options.l1i_size,
            assoc=options.l1i_assoc,
            start_index_bit=block_size_bits,
            is_icache=True,
        )
        l1d_cache = L1Cache(
            size=options.l1d_size,
            assoc=options.l1d_assoc,
            start_index_bit=block_size_bits,
            is_icache=False,
        )
        clk_domain = cpus[i].clk_domain

        l1_cntrl = L1Controller(
            version=i,
            Icache=l1i_cache,
            Dcache=l1d_cache,
            send_evictions=send_evicts(options),
            is_blocked=False,
            transitions_per_cycle=options.ports,
            clk_domain=clk_domain,
            ruby_system=ruby_system,
        )

        cpu_seq = TCCSequencer(
            version=i,
            icache=l1i_cache,
            dcache=l1d_cache,
            tcc_write_buffer_bytes=options.tcc_write_buffer_bytes,
            tcc_write_set_lines=options.tcc_write_set_lines,
            tcc_commit_line_capacity=commit_line_capacity,
            tcc_read_set_lines=options.tcc_read_set_lines,
            tcc_continuous_transactions=options.tcc_continuous_transactions,
            tcc_conflict_backoff_base_cycles=(
                options.tcc_conflict_backoff_base_cycles
            ),
            tcc_conflict_backoff_max_cycles=(
                options.tcc_conflict_backoff_max_cycles
            ),
            tcc_conflict_backoff_core_skew_cycles=(
                options.tcc_conflict_backoff_core_skew_cycles
            ),
            tcc_eager_conflict_abort=options.tcc_eager_conflict_abort,
            tcc_selective_commit_broadcast=(
                options.tcc_selective_commit_broadcast
            ),
            tcc_selective_commit_min_lines=(
                options.tcc_selective_commit_min_lines
            ),
            tcc_event_driven_commit=(
                options.tcc_event_driven_commit
                or options.tcc_strict_commit_boundary
            ),
            tcc_conflict_aware_commit_deferral=(
                options.tcc_conflict_aware_commit_deferral
            ),
            tcc_conflict_aware_commit_max_cycles=(
                options.tcc_conflict_aware_commit_max_cycles
            ),
            tcc_retry_priority_deferral=(
                options.tcc_retry_priority_deferral
            ),
            tcc_retry_priority_exclusive=(
                options.tcc_retry_priority_exclusive
            ),
            tcc_retry_priority_min_aborts=(
                options.tcc_retry_priority_min_aborts
            ),
            tcc_retry_priority_max_cycles=(
                options.tcc_retry_priority_max_cycles
            ),
            tcc_retry_priority_progress_margin_instructions=(
                options.tcc_retry_priority_progress_margin_instructions
            ),
            tcc_retry_abort_bound_check=(
                options.tcc_retry_abort_bound_check
            ),
            tcc_bound_retry_aborts=(
                options.tcc_bound_retry_aborts
            ),
            tcc_enforce_retry_abort_bound=(
                options.tcc_enforce_retry_abort_bound
            ),
            tcc_retry_recovery_timing_check=(
                options.tcc_retry_recovery_timing_check
            ),
            tcc_bound_recovery_pretoken_cycles=(
                options.tcc_bound_recovery_pretoken_cycles
            ),
            tcc_bound_recovery_token_wait_cycles=(
                options.tcc_bound_recovery_token_wait_cycles
            ),
            tcc_bound_recovery_execution_cycles=(
                options.tcc_bound_recovery_execution_cycles
            ),
            tcc_bound_recovery_commit_cycles=(
                options.tcc_bound_recovery_commit_cycles
            ),
            tcc_logical_response_bound_check=(
                options.tcc_logical_response_bound_check
            ),
            tcc_bound_logical_attempt_cycles=(
                options.tcc_bound_logical_attempt_cycles
            ),
            tcc_bound_logical_retry_gap_cycles=(
                options.tcc_bound_logical_retry_gap_cycles
            ),
            tcc_abort_drain_bound_check=(
                options.tcc_abort_drain_bound_check
            ),
            tcc_bound_ifetch_response_cycles=(
                options.tcc_bound_ifetch_response_cycles
            ),
            tcc_bound_data_response_cycles=(
                options.tcc_bound_data_response_cycles
            ),
            tcc_compose_logical_attempt_bound=(
                options.tcc_compose_logical_attempt_bound
            ),
            tcc_enforce_logical_execution_deadline=(
                options.tcc_enforce_logical_execution_deadline
            ),
            tcc_bound_logical_execution_cycles=(
                options.tcc_bound_logical_execution_cycles
            ),
            tcc_enforce_logical_terminal_pretoken_deadline=(
                options.tcc_enforce_logical_terminal_pretoken_deadline
            ),
            tcc_bound_logical_terminal_pretoken_cycles=(
                options.tcc_bound_logical_terminal_pretoken_cycles
            ),
            tcc_enforce_logical_retry_gap_deadline=(
                options.tcc_enforce_logical_retry_gap_deadline
            ),
            tcc_test_retry_gap_extra_delay_cycles=(
                options.tcc_test_retry_gap_extra_delay_cycles
            ),
            tcc_token_hold_bound_check=(
                options.tcc_token_hold_bound_check
            ),
            tcc_fail_stop_protected_service_deadlines=(
                options.tcc_fail_stop_protected_service_deadlines
            ),
            tcc_bound_collect_cycles_per_line=(
                options.tcc_bound_collect_cycles_per_line
            ),
            tcc_bound_install_cycles_per_line=(
                options.tcc_bound_install_cycles_per_line
            ),
            tcc_bound_l1_ack_cycles_per_message=(
                options.tcc_bound_l1_ack_cycles_per_message
            ),
            tcc_bound_release_cycles_per_line=(
                options.tcc_bound_release_cycles_per_line
            ),
            tcc_bound_control_cycles=(
                options.tcc_bound_control_cycles
            ),
            tcc_fifo_wcl_bound_check=(
                options.tcc_fifo_wcl_bound_check
            ),
            tcc_bound_release_to_grant_cycles=(
                options.tcc_bound_release_to_grant_cycles
            ),
            tcc_enforce_release_to_grant_deadline=(
                options.tcc_enforce_release_to_grant_deadline
            ),
            tcc_fifo_end_to_end_bound_check=(
                options.tcc_fifo_end_to_end_bound_check
            ),
            tcc_bound_idle_head_to_grant_cycles=(
                options.tcc_bound_idle_head_to_grant_cycles
            ),
            tcc_enforce_idle_head_to_grant_deadline=(
                options.tcc_enforce_idle_head_to_grant_deadline
            ),
            tcc_bounded_commit_prepare=(
                options.tcc_bounded_commit_prepare
            ),
            tcc_commit_prepare_retry_budget=(
                options.tcc_commit_prepare_retry_budget
            ),
            tcc_test_pretoken_delay_cycles=(
                options.tcc_test_pretoken_delay_cycles
            ),
            tcc_test_pretoken_delay_once=(
                options.tcc_test_pretoken_delay_once
            ),
            tcc_test_release_to_grant_delay_cycles=(
                options.tcc_test_release_to_grant_delay_cycles
            ),
            tcc_test_release_to_grant_delay_once=(
                options.tcc_test_release_to_grant_delay_once
            ),
            clk_domain=clk_domain,
            ruby_system=ruby_system,
        )
        l1_cntrl.sequencer = cpu_seq
        setattr(ruby_system, f"l1_cntrl{i}", l1_cntrl)

        l1_cntrl.mandatoryQueue = MessageBuffer()
        l1_cntrl.requestFromCache = MessageBuffer(ordered=True)
        l1_cntrl.requestFromCache.out_port = ruby_system.network.in_port
        l1_cntrl.requestToCache = MessageBuffer(ordered=True)
        l1_cntrl.requestToCache.in_port = ruby_system.network.out_port
        l1_cntrl.responseToCache = MessageBuffer(ordered=True)
        l1_cntrl.responseToCache.in_port = ruby_system.network.out_port
        l1_cntrl.commitRequestFromCache = MessageBuffer(ordered=True)
        l1_cntrl.commitRequestFromCache.out_port = ruby_system.network.in_port
        l1_cntrl.commitRequestToCache = MessageBuffer(ordered=True)
        l1_cntrl.commitRequestToCache.in_port = ruby_system.network.out_port
        l1_cntrl.commitResponseToCache = MessageBuffer(ordered=True)
        l1_cntrl.commitResponseToCache.in_port = ruby_system.network.out_port

        cpu_sequencers.append(cpu_seq)
        l1_cntrl_nodes.append(l1_cntrl)

    mem_dirs, rom_dir = create_directories(
        options, bootmem, ruby_system, system
    )
    dir_cntrl_nodes = list(mem_dirs)
    if rom_dir is not None:
        dir_cntrl_nodes.append(rom_dir)

    for dir_cntrl in dir_cntrl_nodes:
        dir_cntrl.number_of_TBEs = options.tcc_directory_tbes
        dir_cntrl.requestToDir = MessageBuffer(ordered=True)
        dir_cntrl.requestToDir.in_port = ruby_system.network.out_port
        dir_cntrl.responseFromDir = MessageBuffer(ordered=True)
        dir_cntrl.responseFromDir.out_port = ruby_system.network.in_port
        dir_cntrl.commitRequestToDir = MessageBuffer(ordered=True)
        dir_cntrl.commitRequestToDir.in_port = ruby_system.network.out_port
        dir_cntrl.commitResponseFromDir = MessageBuffer(ordered=True)
        dir_cntrl.commitResponseFromDir.out_port = ruby_system.network.in_port
        dir_cntrl.requestToMemory = MessageBuffer()
        dir_cntrl.commitRequestToMemory = MessageBuffer(ordered=True)
        dir_cntrl.responseFromMemory = MessageBuffer()
        dir_cntrl.tcc_protected_commit_memory = (
            options.tcc_protected_commit_memory
        )

    ruby_system.network.number_of_virtual_networks = 5
    ruby_system.tm_enabled = True
    ruby_system.tcc_protocol_enabled = True
    ruby_system.tcc_fair_commit_arbiter = protocol == "TCC_OPT"
    ruby_system.tcc_adaptive_commit_arbiter = protocol == "TCC_ADAPT"
    ruby_system.tcc_timestamp_commit_arbiter = (
        options.tcc_timestamp_commit_arbiter
    )
    ruby_system.tcc_commit_overhead_cycles = (
        options.tcc_commit_overhead_cycles
    )
    ruby_system.tcc_commit_bytes_per_cycle = options.tcc_commit_bytes_per_cycle
    ruby_system.tcc_adaptive_enqueue_threshold = (
        options.tcc_adaptive_enqueue_threshold
    )
    ruby_system.tcc_adaptive_min_contenders = (
        options.tcc_adaptive_min_contenders
    )
    ruby_system.tcc_adaptive_activation_losses = (
        options.tcc_adaptive_activation_losses
    )
    ruby_system.tcc_adaptive_bypass_limit = options.tcc_adaptive_bypass_limit
    topology = create_topology(l1_cntrl_nodes + dir_cntrl_nodes, options)
    return cpu_sequencers, mem_dirs, topology

#!/usr/bin/env python3
"""Summarize strict-FIFO contention runs and check timing invariants."""

import argparse
import csv
from pathlib import Path


STAT_SUFFIXES = {
    "commits": "m_tm_commits",
    "aborts": "m_tm_aborts",
    "retries": "m_tcc_commit_retries",
    "commit_wait": "m_tm_commit_wait_cycles",
    "commit_wait_samples": "m_tm_commit_wait_transactions",
    "max_commit_wait": "m_tm_max_commit_wait_cycles",
    "fifo_enqueues": "m_tcc_fifo_enqueues",
    "fifo_grants": "m_tcc_fifo_grants",
    "fifo_cancellations": "m_tcc_fifo_cancellations",
    "fifo_reorders": "m_tcc_fifo_same_tick_reorders",
    "requests_ahead": "m_tcc_fifo_requests_ahead",
    "max_requests_ahead": "m_tcc_fifo_max_requests_ahead",
    "fifo_wait": "m_tcc_fifo_queue_wait_cycles",
    "max_fifo_wait": "m_tcc_fifo_max_queue_wait_cycles",
    "service_gap": "m_tcc_fifo_release_to_grant_cycles",
    "service_gap_samples": "m_tcc_fifo_release_to_grant_samples",
    "max_service_gap": "m_tcc_fifo_max_release_to_grant_cycles",
    "combined_publish_wait": "m_tcc_commit_publish_wait_cycles",
    "max_combined_publish_wait": "m_tcc_max_commit_publish_wait_cycles",
    "install_wait": "m_tcc_commit_install_wait_cycles",
    "install_wait_samples": "m_tcc_commit_install_wait_transactions",
    "max_install_wait": "m_tcc_max_commit_install_wait_cycles",
    "l1_publish_wait": "m_tcc_commit_l1_publish_wait_cycles",
    "l1_publish_wait_samples": "m_tcc_commit_l1_publish_wait_transactions",
    "max_l1_publish_wait": "m_tcc_max_commit_l1_publish_wait_cycles",
    "max_install_acks": "m_tcc_max_commit_install_acks_per_transaction",
    "max_publish_acks": "m_tcc_max_commit_publish_acks_per_transaction",
    "install_tail": "m_tcc_publish_install_tail_transactions",
    "l1_tail": "m_tcc_publish_l1_tail_transactions",
    "tied_tail": "m_tcc_publish_tied_tail_transactions",
    "token_hold": "m_tcc_token_hold_cycles",
    "token_samples": "m_tcc_token_hold_transactions",
    "max_token_hold": "m_tcc_max_token_hold_cycles",
    "configured_h_bound": "m_tcc_configured_token_hold_bound_cycles",
    "h_bound_checks": "m_tcc_token_hold_bound_checks",
    "h_bound_violations": "m_tcc_token_hold_bound_violations",
    "h_bound_overflow_exclusions":
        "m_tcc_token_hold_bound_overflow_exclusions",
    "max_checked_token_hold": "m_tcc_max_checked_token_hold_cycles",
    "configured_packet_bound": "m_tcc_configured_packet_bound_cycles",
    "configured_collect_bound": "m_tcc_configured_collect_bound_cycles",
    "configured_install_bound": "m_tcc_configured_install_bound_cycles",
    "configured_l1_publish_bound":
        "m_tcc_configured_l1_publish_bound_cycles",
    "configured_publish_bound": "m_tcc_configured_publish_bound_cycles",
    "configured_release_bound": "m_tcc_configured_release_bound_cycles",
    "configured_control_bound": "m_tcc_configured_control_bound_cycles",
    "phase_bound_checks": "m_tcc_token_hold_phase_bound_checks",
    "phase_bound_violations": "m_tcc_token_hold_phase_bound_violations",
    "max_checked_packet": "m_tcc_max_checked_packet_cycles",
    "max_checked_collect": "m_tcc_max_checked_collect_cycles",
    "max_checked_install": "m_tcc_max_checked_install_cycles",
    "max_checked_l1_publish": "m_tcc_max_checked_l1_publish_cycles",
    "max_checked_publish": "m_tcc_max_checked_publish_cycles",
    "max_checked_release": "m_tcc_max_checked_release_cycles",
    "max_checked_control": "m_tcc_max_checked_control_cycles",
    "configured_p_bound":
        "m_tcc_configured_release_to_grant_bound_cycles",
    "p_bound_checks": "m_tcc_release_to_grant_bound_checks",
    "p_bound_violations": "m_tcc_release_to_grant_bound_violations",
    "max_checked_p": "m_tcc_max_checked_release_to_grant_cycles",
    "configured_wcl_bound": "m_tcc_configured_fifo_wcl_bound_cycles",
    "wcl_bound_checks": "m_tcc_fifo_wcl_bound_checks",
    "wcl_bound_violations": "m_tcc_fifo_wcl_bound_violations",
    "wcl_overflow_exclusions":
        "m_tcc_fifo_wcl_bound_overflow_exclusions",
    "wcl_ordered_exclusions":
        "m_tcc_fifo_wcl_bound_ordered_exclusions",
    "max_checked_wcl": "m_tcc_max_checked_fifo_wcl_cycles",
}

MAXIMUM_STATS = {
    "max_commit_wait",
    "max_requests_ahead",
    "max_fifo_wait",
    "max_service_gap",
    "max_combined_publish_wait",
    "max_install_wait",
    "max_l1_publish_wait",
    "max_install_acks",
    "max_publish_acks",
    "max_token_hold",
    "configured_h_bound",
    "max_checked_token_hold",
    "configured_packet_bound",
    "configured_collect_bound",
    "configured_install_bound",
    "configured_l1_publish_bound",
    "configured_publish_bound",
    "configured_release_bound",
    "configured_control_bound",
    "max_checked_packet",
    "max_checked_collect",
    "max_checked_install",
    "max_checked_l1_publish",
    "max_checked_publish",
    "max_checked_release",
    "max_checked_control",
    "configured_p_bound",
    "max_checked_p",
    "configured_wcl_bound",
    "max_checked_wcl",
}

FIELDS = [
    "cores",
    "validation",
    "simTicks",
    "weak_scale_time_vs_4c",
    "commits",
    "aborts",
    "retries",
    "retries_per_commit",
    "commit_throughput_per_million_ticks",
    "commit_wait_cycles",
    "avg_commit_wait_cycles",
    "max_commit_wait_cycles",
    "fifo_enqueues",
    "fifo_grants",
    "fifo_cancellations",
    "fifo_conservation_pass",
    "fifo_same_tick_reorders",
    "requests_ahead_sum",
    "avg_requests_ahead",
    "max_requests_ahead",
    "structural_limit_n_minus_1",
    "structural_bound_pass",
    "fifo_queue_wait_cycles",
    "avg_fifo_queue_wait_cycles",
    "max_fifo_queue_wait_cycles",
    "fifo_queue_wait_fraction",
    "release_to_grant_cycles",
    "release_to_grant_samples",
    "avg_release_to_grant_cycles",
    "max_release_to_grant_cycles_p",
    "combined_publish_wait_cycles",
    "max_combined_publish_wait_cycles",
    "install_wait_cycles",
    "install_wait_samples",
    "avg_install_wait_cycles",
    "max_install_wait_cycles",
    "l1_publish_wait_cycles",
    "l1_publish_wait_samples",
    "avg_l1_publish_wait_cycles",
    "max_l1_publish_wait_cycles",
    "max_install_acks_per_transaction",
    "max_publish_acks_per_transaction",
    "install_tail_transactions",
    "l1_tail_transactions",
    "tied_tail_transactions",
    "publish_tail_conservation_pass",
    "publish_total_envelope_pass",
    "publish_max_decomposition_pass",
    "token_hold_cycles",
    "token_hold_samples",
    "avg_token_hold_cycles",
    "max_token_hold_cycles",
    "configured_h_bound_cycles",
    "h_bound_checks",
    "h_bound_violations",
    "h_bound_overflow_exclusions",
    "h_bound_coverage_pass",
    "static_h_bound_pass",
    "max_checked_token_hold_cycles",
    "min_h_bound_slack_cycles",
    "configured_packet_bound_cycles",
    "configured_collect_bound_cycles",
    "configured_install_bound_cycles",
    "configured_l1_publish_bound_cycles",
    "configured_publish_bound_cycles",
    "configured_release_bound_cycles",
    "configured_control_bound_cycles",
    "max_checked_packet_cycles",
    "max_checked_collect_cycles",
    "max_checked_install_cycles",
    "max_checked_l1_publish_cycles",
    "max_checked_publish_cycles",
    "max_checked_release_cycles",
    "max_checked_control_cycles",
    "phase_bound_checks",
    "phase_bound_violations",
    "phase_bound_coverage_pass",
    "phase_component_formula_pass",
    "static_phase_bounds_pass",
    "configured_p_bound_cycles",
    "p_bound_checks",
    "p_bound_violations",
    "max_checked_p_cycles",
    "p_bound_coverage_pass",
    "static_p_bound_pass",
    "configured_wcl_bound_cycles",
    "wcl_bound_checks",
    "wcl_bound_violations",
    "wcl_overflow_exclusions",
    "wcl_ordered_exclusions",
    "max_checked_wcl_cycles",
    "wcl_bound_coverage_pass",
    "static_wcl_formula_pass",
    "static_wcl_bound_pass",
    "decomposition_delta_cycles",
    "decomposition_pass",
    "measured_component_bound_cycles",
    "observed_wcl_cycles",
    "measured_bound_pass",
    "registered_request_boundary_r_cycles",
    "observed_a_analytic_bound_cycles",
    "observed_a_analytic_bound_pass",
    "n_core_analytic_bound_cycles",
    "n_core_analytic_bound_pass",
]


def read_stats(path):
    stats = []
    sim_ticks = None
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            fields = line.split()
            if len(fields) < 2:
                continue
            try:
                value = float(fields[1])
            except ValueError:
                continue
            if fields[0] == "simTicks":
                sim_ticks = int(value)
            stats.append((fields[0], value))
    if sim_ticks is None:
        raise ValueError(f"{path}: simTicks not found")
    return stats, sim_ticks


def aggregate(stats, suffix, maximum=False):
    values = [value for name, value in stats if name.endswith(suffix)]
    if not values:
        raise ValueError(f"stat suffix not found: {suffix}")
    value = max(values) if maximum else sum(values)
    return int(round(value))


def read_run_status(root):
    status = {}
    summary = root / "summary.tsv"
    with summary.open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            status[int(row["cores"])] = (
                int(row["exit"]) == 0 and int(row["pass"]) == 1
            )
    return status


def ratio(numerator, denominator):
    return 0.0 if not denominator else numerator / denominator


def summarize(root):
    run_status = read_run_status(root)
    runs = []
    run_dirs = [
        path
        for path in root.glob("fifo_p*")
        if path.is_dir() and path.name[6:].isdigit()
    ]
    for run_dir in sorted(run_dirs, key=lambda path: int(path.name[6:])):
        cores = int(run_dir.name[6:])
        stats, sim_ticks = read_stats(run_dir / "stats.txt")
        values = {
            label: aggregate(stats, suffix, label in MAXIMUM_STATS)
            for label, suffix in STAT_SUFFIXES.items()
        }

        commits = values["commits"]
        enqueues = values["fifo_enqueues"]
        grants = values["fifo_grants"]
        cancellations = values["fifo_cancellations"]
        commit_wait = values["commit_wait"]
        fifo_wait = values["fifo_wait"]
        token_hold = values["token_hold"]
        decomposition_delta = commit_wait - fifo_wait - token_hold
        measured_component_bound = (
            values["max_fifo_wait"] + values["max_token_hold"]
        )
        registered_boundary = 1
        observed_a_analytic_bound = (
            registered_boundary
            + values["max_requests_ahead"]
            * (values["max_token_hold"] + values["max_service_gap"])
            + values["max_token_hold"]
        )
        n_core_analytic_bound = (
            registered_boundary
            + (cores - 1)
            * (values["max_token_hold"] + values["max_service_gap"])
            + values["max_token_hold"]
        )
        configured_component_total = (
            values["configured_packet_bound"]
            + values["configured_collect_bound"]
            + values["configured_publish_bound"]
            + values["configured_release_bound"]
            + values["configured_control_bound"]
        )
        configured_wcl_formula = (
            registered_boundary
            + (cores - 1)
            * (values["configured_h_bound"] +
               values["configured_p_bound"])
            + values["configured_h_bound"]
        )
        phase_pairs = (
            ("max_checked_packet", "configured_packet_bound"),
            ("max_checked_collect", "configured_collect_bound"),
            ("max_checked_install", "configured_install_bound"),
            ("max_checked_l1_publish", "configured_l1_publish_bound"),
            ("max_checked_publish", "configured_publish_bound"),
            ("max_checked_release", "configured_release_bound"),
            ("max_checked_control", "configured_control_bound"),
        )

        row = {
            "cores": cores,
            "validation": "PASS" if run_status.get(cores, False) else "FAIL",
            "simTicks": sim_ticks,
            "commits": commits,
            "aborts": values["aborts"],
            "retries": values["retries"],
            "retries_per_commit": ratio(values["retries"], commits),
            "commit_throughput_per_million_ticks": ratio(
                commits * 1_000_000, sim_ticks
            ),
            "commit_wait_cycles": commit_wait,
            "avg_commit_wait_cycles": ratio(
                commit_wait, values["commit_wait_samples"]
            ),
            "max_commit_wait_cycles": values["max_commit_wait"],
            "fifo_enqueues": enqueues,
            "fifo_grants": grants,
            "fifo_cancellations": cancellations,
            "fifo_conservation_pass": int(enqueues == grants + cancellations),
            "fifo_same_tick_reorders": values["fifo_reorders"],
            "requests_ahead_sum": values["requests_ahead"],
            "avg_requests_ahead": ratio(values["requests_ahead"], enqueues),
            "max_requests_ahead": values["max_requests_ahead"],
            "structural_limit_n_minus_1": cores - 1,
            "structural_bound_pass": int(
                values["max_requests_ahead"] <= cores - 1
            ),
            "fifo_queue_wait_cycles": fifo_wait,
            "avg_fifo_queue_wait_cycles": ratio(fifo_wait, grants),
            "max_fifo_queue_wait_cycles": values["max_fifo_wait"],
            "fifo_queue_wait_fraction": ratio(fifo_wait, commit_wait),
            "release_to_grant_cycles": values["service_gap"],
            "release_to_grant_samples": values["service_gap_samples"],
            "avg_release_to_grant_cycles": ratio(
                values["service_gap"], values["service_gap_samples"]
            ),
            "max_release_to_grant_cycles_p": values["max_service_gap"],
            "combined_publish_wait_cycles": values["combined_publish_wait"],
            "max_combined_publish_wait_cycles":
                values["max_combined_publish_wait"],
            "install_wait_cycles": values["install_wait"],
            "install_wait_samples": values["install_wait_samples"],
            "avg_install_wait_cycles": ratio(
                values["install_wait"], values["install_wait_samples"]
            ),
            "max_install_wait_cycles": values["max_install_wait"],
            "l1_publish_wait_cycles": values["l1_publish_wait"],
            "l1_publish_wait_samples": values["l1_publish_wait_samples"],
            "avg_l1_publish_wait_cycles": ratio(
                values["l1_publish_wait"],
                values["l1_publish_wait_samples"],
            ),
            "max_l1_publish_wait_cycles": values["max_l1_publish_wait"],
            "max_install_acks_per_transaction": values["max_install_acks"],
            "max_publish_acks_per_transaction": values["max_publish_acks"],
            "install_tail_transactions": values["install_tail"],
            "l1_tail_transactions": values["l1_tail"],
            "tied_tail_transactions": values["tied_tail"],
            "publish_tail_conservation_pass": int(
                values["install_wait_samples"] ==
                    values["l1_publish_wait_samples"] ==
                    values["install_tail"] + values["l1_tail"] +
                    values["tied_tail"]
            ),
            "publish_total_envelope_pass": int(
                max(values["install_wait"], values["l1_publish_wait"])
                    <= values["combined_publish_wait"]
                    <= values["install_wait"] + values["l1_publish_wait"]
            ),
            "publish_max_decomposition_pass": int(
                max(values["max_install_wait"],
                    values["max_l1_publish_wait"]) ==
                    values["max_combined_publish_wait"]
            ),
            "token_hold_cycles": token_hold,
            "token_hold_samples": values["token_samples"],
            "avg_token_hold_cycles": ratio(
                token_hold, values["token_samples"]
            ),
            "max_token_hold_cycles": values["max_token_hold"],
            "configured_h_bound_cycles": values["configured_h_bound"],
            "h_bound_checks": values["h_bound_checks"],
            "h_bound_violations": values["h_bound_violations"],
            "h_bound_overflow_exclusions":
                values["h_bound_overflow_exclusions"],
            "h_bound_coverage_pass": int(
                commits == values["h_bound_checks"] +
                    values["h_bound_overflow_exclusions"]
            ),
            "static_h_bound_pass": int(
                values["h_bound_checks"] > 0 and
                values["h_bound_violations"] == 0
            ),
            "max_checked_token_hold_cycles":
                values["max_checked_token_hold"],
            "min_h_bound_slack_cycles":
                values["configured_h_bound"] -
                values["max_checked_token_hold"],
            "configured_packet_bound_cycles":
                values["configured_packet_bound"],
            "configured_collect_bound_cycles":
                values["configured_collect_bound"],
            "configured_install_bound_cycles":
                values["configured_install_bound"],
            "configured_l1_publish_bound_cycles":
                values["configured_l1_publish_bound"],
            "configured_publish_bound_cycles":
                values["configured_publish_bound"],
            "configured_release_bound_cycles":
                values["configured_release_bound"],
            "configured_control_bound_cycles":
                values["configured_control_bound"],
            "max_checked_packet_cycles": values["max_checked_packet"],
            "max_checked_collect_cycles": values["max_checked_collect"],
            "max_checked_install_cycles": values["max_checked_install"],
            "max_checked_l1_publish_cycles":
                values["max_checked_l1_publish"],
            "max_checked_publish_cycles": values["max_checked_publish"],
            "max_checked_release_cycles": values["max_checked_release"],
            "max_checked_control_cycles": values["max_checked_control"],
            "phase_bound_checks": values["phase_bound_checks"],
            "phase_bound_violations": values["phase_bound_violations"],
            "phase_bound_coverage_pass": int(
                values["phase_bound_checks"] == 7 * values["h_bound_checks"]
            ),
            "phase_component_formula_pass": int(
                values["configured_publish_bound"] ==
                    max(values["configured_install_bound"],
                        values["configured_l1_publish_bound"])
                and configured_component_total ==
                    values["configured_h_bound"]
            ),
            "static_phase_bounds_pass": int(
                values["phase_bound_checks"] > 0
                and values["phase_bound_violations"] == 0
                and all(values[actual] <= values[bound]
                        for actual, bound in phase_pairs)
            ),
            "configured_p_bound_cycles": values["configured_p_bound"],
            "p_bound_checks": values["p_bound_checks"],
            "p_bound_violations": values["p_bound_violations"],
            "max_checked_p_cycles": values["max_checked_p"],
            "p_bound_coverage_pass": int(
                values["p_bound_checks"] == values["service_gap_samples"]
            ),
            "static_p_bound_pass": int(
                values["p_bound_checks"] > 0
                and values["p_bound_violations"] == 0
                and values["max_checked_p"] <= values["configured_p_bound"]
            ),
            "configured_wcl_bound_cycles": values["configured_wcl_bound"],
            "wcl_bound_checks": values["wcl_bound_checks"],
            "wcl_bound_violations": values["wcl_bound_violations"],
            "wcl_overflow_exclusions": values["wcl_overflow_exclusions"],
            "wcl_ordered_exclusions": values["wcl_ordered_exclusions"],
            "max_checked_wcl_cycles": values["max_checked_wcl"],
            "wcl_bound_coverage_pass": int(
                commits == values["wcl_bound_checks"]
                    + values["wcl_overflow_exclusions"]
                    + values["wcl_ordered_exclusions"]
            ),
            "static_wcl_formula_pass": int(
                values["configured_wcl_bound"] == configured_wcl_formula
            ),
            "static_wcl_bound_pass": int(
                values["wcl_bound_checks"] > 0
                and values["wcl_bound_violations"] == 0
                and values["max_checked_wcl"] <=
                    values["configured_wcl_bound"]
            ),
            "decomposition_delta_cycles": decomposition_delta,
            "decomposition_pass": int(
                cancellations == 0 and decomposition_delta == 0
            ),
            "measured_component_bound_cycles": measured_component_bound,
            "observed_wcl_cycles": values["max_commit_wait"],
            "measured_bound_pass": int(
                values["max_commit_wait"] <= measured_component_bound
            ),
            "registered_request_boundary_r_cycles": registered_boundary,
            "observed_a_analytic_bound_cycles": observed_a_analytic_bound,
            "observed_a_analytic_bound_pass": int(
                values["max_commit_wait"] <= observed_a_analytic_bound
            ),
            "n_core_analytic_bound_cycles": n_core_analytic_bound,
            "n_core_analytic_bound_pass": int(
                values["max_commit_wait"] <= n_core_analytic_bound
            ),
        }
        runs.append(row)

    if not runs:
        raise ValueError(f"no fifo_p* runs found under {root}")
    base_ticks = runs[0]["simTicks"]
    for row in runs:
        row["weak_scale_time_vs_4c"] = ratio(row["simTicks"], base_ticks)
    return runs


def format_value(name, value):
    if isinstance(value, float):
        if name.endswith("fraction"):
            return f"{value:.6f}"
        return f"{value:.3f}"
    return str(value)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("result_root", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()

    runs = summarize(args.result_root)
    output = args.output or args.result_root / "fifo_predictability.tsv"
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=FIELDS, delimiter="\t")
        writer.writeheader()
        for row in runs:
            writer.writerow({name: format_value(name, row[name]) for name in FIELDS})

    for row in runs:
        if (
            row["validation"] != "PASS"
            or row["aborts"] != 0
            or not row["fifo_conservation_pass"]
            or not row["structural_bound_pass"]
            or not row["decomposition_pass"]
            or not row["h_bound_coverage_pass"]
            or not row["static_h_bound_pass"]
            or not row["phase_bound_coverage_pass"]
            or not row["phase_component_formula_pass"]
            or not row["static_phase_bounds_pass"]
            or not row["p_bound_coverage_pass"]
            or not row["static_p_bound_pass"]
            or not row["wcl_bound_coverage_pass"]
            or not row["static_wcl_formula_pass"]
            or not row["static_wcl_bound_pass"]
            or not row["measured_bound_pass"]
            or row["release_to_grant_samples"] == 0
            or not row["publish_tail_conservation_pass"]
            or not row["publish_total_envelope_pass"]
            or not row["publish_max_decomposition_pass"]
            or not row["observed_a_analytic_bound_pass"]
            or not row["n_core_analytic_bound_pass"]
        ):
            raise SystemExit(1)
    print(output)


if __name__ == "__main__":
    main()

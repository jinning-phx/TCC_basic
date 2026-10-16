#!/usr/bin/env python3
"""Check static FIFO timing bounds in oracle-validated STAMP runs."""

import argparse
import csv
import re
from pathlib import Path


SUM_STATS = {
    "commits": "m_tm_commits",
    "aborts": "m_tm_aborts",
    "write_overflows": "m_tcc_write_overflows",
    "h_checks": "m_tcc_token_hold_bound_checks",
    "h_violations": "m_tcc_token_hold_bound_violations",
    "h_overflow_exclusions": "m_tcc_token_hold_bound_overflow_exclusions",
    "phase_checks": "m_tcc_token_hold_phase_bound_checks",
    "phase_violations": "m_tcc_token_hold_phase_bound_violations",
    "p_samples": "m_tcc_fifo_release_to_grant_samples",
    "p_checks": "m_tcc_release_to_grant_bound_checks",
    "p_violations": "m_tcc_release_to_grant_bound_violations",
    "wcl_checks": "m_tcc_fifo_wcl_bound_checks",
    "wcl_violations": "m_tcc_fifo_wcl_bound_violations",
    "wcl_overflow_exclusions": "m_tcc_fifo_wcl_bound_overflow_exclusions",
    "wcl_ordered_exclusions": "m_tcc_fifo_wcl_bound_ordered_exclusions",
}

MAX_STATS = {
    "h_bound": "m_tcc_configured_token_hold_bound_cycles",
    "h_actual": "m_tcc_max_checked_token_hold_cycles",
    "p_bound": "m_tcc_configured_release_to_grant_bound_cycles",
    "p_actual": "m_tcc_max_checked_release_to_grant_cycles",
    "wcl_bound": "m_tcc_configured_fifo_wcl_bound_cycles",
    "wcl_actual": "m_tcc_max_checked_fifo_wcl_cycles",
    "packet_bound": "m_tcc_configured_packet_bound_cycles",
    "packet_actual": "m_tcc_max_checked_packet_cycles",
    "collect_bound": "m_tcc_configured_collect_bound_cycles",
    "collect_actual": "m_tcc_max_checked_collect_cycles",
    "install_bound": "m_tcc_configured_install_bound_cycles",
    "install_actual": "m_tcc_max_checked_install_cycles",
    "l1_publish_bound": "m_tcc_configured_l1_publish_bound_cycles",
    "l1_publish_actual": "m_tcc_max_checked_l1_publish_cycles",
    "publish_bound": "m_tcc_configured_publish_bound_cycles",
    "publish_actual": "m_tcc_max_checked_publish_cycles",
    "release_bound": "m_tcc_configured_release_bound_cycles",
    "release_actual": "m_tcc_max_checked_release_cycles",
    "control_bound": "m_tcc_configured_control_bound_cycles",
    "control_actual": "m_tcc_max_checked_control_cycles",
}

FIELDS = [
    "benchmark", "cores", "result_status", "validation", "error",
    "simTicks", "commits", "aborts",
    "abort_rate_pct", "write_overflows", "h_checks",
    "h_overflow_exclusions", "h_violations", "h_actual", "h_bound",
    "h_coverage_pass", "phase_checks", "phase_violations",
    "phase_coverage_pass", "tightest_phase", "tightest_phase_utilization",
    "p_samples", "p_checks", "p_violations", "p_actual", "p_bound",
    "p_coverage_pass", "p_status", "wcl_checks", "wcl_overflow_exclusions",
    "wcl_ordered_exclusions", "wcl_violations", "wcl_actual", "wcl_bound",
    "wcl_coverage_pass", "wcl_formula_pass", "bound_validation",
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
    return int(round(max(values) if maximum else sum(values)))


def status(path):
    return path.read_text(encoding="utf-8").strip() if path.exists() else "MISSING"


def incomplete_row(benchmark, cores, oracle, error):
    row = {field: "" for field in FIELDS}
    row.update({
        "benchmark": benchmark,
        "cores": cores,
        "result_status": "INCOMPLETE",
        "validation": oracle,
        "error": error,
        "p_status": "NOT_EVALUATED",
        "bound_validation": "FAIL",
    })
    return row


def summarize(root):
    rows = []
    pattern = re.compile(r"(.+)_fifo_p([0-9]+)$")
    for run_dir in sorted(path for path in root.iterdir() if path.is_dir()):
        match = pattern.fullmatch(run_dir.name)
        if not match:
            continue
        benchmark, cores_text = match.groups()
        cores = int(cores_text)
        oracle = status(run_dir / "validation.status")
        try:
            stats, sim_ticks = read_stats(run_dir / "stats.txt")
            values = {
                name: aggregate(stats, suffix)
                for name, suffix in SUM_STATS.items()
            }
            values.update({
                name: aggregate(stats, suffix, maximum=True)
                for name, suffix in MAX_STATS.items()
            })
        except (OSError, ValueError) as error:
            rows.append(incomplete_row(
                benchmark, cores, oracle, str(error).replace("\t", " ")
            ))
            continue

        commits = values["commits"]
        aborts = values["aborts"]
        h_coverage = commits == (
            values["h_checks"] + values["h_overflow_exclusions"]
        )
        phase_coverage = values["phase_checks"] == 7 * values["h_checks"]
        p_coverage = values["p_checks"] == values["p_samples"]
        wcl_coverage = commits == (
            values["wcl_checks"] + values["wcl_overflow_exclusions"]
            + values["wcl_ordered_exclusions"]
        )
        expected_wcl = (
            1 + (cores - 1) * (values["h_bound"] + values["p_bound"])
            + values["h_bound"]
        )
        wcl_formula = values["wcl_bound"] == expected_wcl

        phase_names = (
            "packet", "collect", "install", "l1_publish", "publish",
            "release", "control",
        )
        phase_utilization = {
            phase: (
                values[f"{phase}_actual"] / values[f"{phase}_bound"]
                if values[f"{phase}_bound"] else 0.0
            )
            for phase in phase_names
        }
        tightest_phase = max(phase_utilization, key=phase_utilization.get)
        p_status = "PASS" if values["p_samples"] else "NO_BACKLOG_SAMPLE"
        bounds_ok = (
            oracle == "PASS" and values["h_checks"] > 0
            and h_coverage and values["h_violations"] == 0
            and phase_coverage and values["phase_violations"] == 0
            and p_coverage and values["p_violations"] == 0
            and values["wcl_checks"] > 0 and wcl_coverage
            and wcl_formula and values["wcl_violations"] == 0
        )

        row = {
            "benchmark": benchmark,
            "cores": cores,
            "result_status": "COMPLETE",
            "validation": oracle,
            "error": "",
            "simTicks": sim_ticks,
            "commits": commits,
            "aborts": aborts,
            "abort_rate_pct": 100.0 * aborts / (commits + aborts)
                if commits + aborts else 0.0,
            "write_overflows": values["write_overflows"],
            "h_checks": values["h_checks"],
            "h_overflow_exclusions": values["h_overflow_exclusions"],
            "h_violations": values["h_violations"],
            "h_actual": values["h_actual"],
            "h_bound": values["h_bound"],
            "h_coverage_pass": int(h_coverage),
            "phase_checks": values["phase_checks"],
            "phase_violations": values["phase_violations"],
            "phase_coverage_pass": int(phase_coverage),
            "tightest_phase": tightest_phase,
            "tightest_phase_utilization": phase_utilization[tightest_phase],
            "p_samples": values["p_samples"],
            "p_checks": values["p_checks"],
            "p_violations": values["p_violations"],
            "p_actual": values["p_actual"],
            "p_bound": values["p_bound"],
            "p_coverage_pass": int(p_coverage),
            "p_status": p_status,
            "wcl_checks": values["wcl_checks"],
            "wcl_overflow_exclusions": values["wcl_overflow_exclusions"],
            "wcl_ordered_exclusions": values["wcl_ordered_exclusions"],
            "wcl_violations": values["wcl_violations"],
            "wcl_actual": values["wcl_actual"],
            "wcl_bound": values["wcl_bound"],
            "wcl_coverage_pass": int(wcl_coverage),
            "wcl_formula_pass": int(wcl_formula),
            "bound_validation": "PASS" if bounds_ok else "FAIL",
        }
        rows.append(row)
    if not rows:
        raise ValueError(f"no *_fifo_pN STAMP results found under {root}")
    return rows


def format_value(value):
    return f"{value:.6f}" if isinstance(value, float) else str(value)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("result_root", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    rows = summarize(args.result_root)
    output = args.output or args.result_root / "fifo_static_bounds.tsv"
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=FIELDS, delimiter="\t")
        writer.writeheader()
        for row in rows:
            writer.writerow({key: format_value(row[key]) for key in FIELDS})
    print(output)
    if any(row["bound_validation"] != "PASS" for row in rows):
        raise SystemExit(1)


if __name__ == "__main__":
    main()

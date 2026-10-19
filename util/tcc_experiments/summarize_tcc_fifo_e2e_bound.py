#!/usr/bin/env python3
"""Check strict-FIFO admission-to-terminal H/G/A bounds."""

import argparse
import csv
import sys
from pathlib import Path


SUM_SUFFIXES = {
    "commits": "m_tm_commits",
    "aborts": "m_tm_aborts",
    "enqueues": "m_tcc_fifo_enqueues",
    "grants": "m_tcc_fifo_grants",
    "cancellations": "m_tcc_fifo_cancellations",
    "a_samples": "m_tcc_fifo_idle_head_to_grant_samples",
    "a_checks": "m_tcc_idle_head_to_grant_bound_checks",
    "a_violations": "m_tcc_idle_head_to_grant_bound_violations",
    "deadline_arms": "m_tcc_idle_head_deadline_arms",
    "deadline_met": "m_tcc_idle_head_deadline_met_grants",
    "deadline_demotions": "m_tcc_idle_head_deadline_demotions",
    "deadline_cancellations": "m_tcc_idle_head_deadline_cancellations",
    "deadline_aborts": "m_tcc_idle_head_deadline_aborts",
    "g_deadline_arms": "m_tcc_fifo_handoff_deadline_arms",
    "g_deadline_met": "m_tcc_fifo_handoff_deadline_met_grants",
    "g_deadline_demotions": "m_tcc_fifo_handoff_deadline_demotions",
    "g_deadline_cancellations": (
        "m_tcc_fifo_handoff_deadline_cancellations"
    ),
    "g_deadline_aborts": "m_tcc_fifo_handoff_deadline_aborts",
    "g_head_transfer_arms": (
        "m_tcc_fifo_handoff_deadline_head_transfer_arms"
    ),
    "g_handoff_checks": "m_tcc_fifo_handoff_bound_checks",
    "g_handoff_violations": "m_tcc_fifo_handoff_bound_violations",
    "h_violations": "m_tcc_token_hold_bound_violations",
    "g_violations": "m_tcc_release_to_grant_bound_violations",
    "e2e_checks": "m_tcc_fifo_e2e_bound_checks",
    "e2e_violations": "m_tcc_fifo_e2e_bound_violations",
    "overflow_exclusions": "m_tcc_fifo_e2e_bound_overflow_exclusions",
    "ordered_exclusions": "m_tcc_fifo_e2e_bound_ordered_exclusions",
    "abort_exclusions": "m_tcc_fifo_e2e_bound_abort_exclusions",
    "preadmission_exclusions": "m_tcc_fifo_e2e_bound_preadmission_exclusions",
    "test_gate_exclusions": "m_tcc_fifo_e2e_bound_test_gate_exclusions",
    "head_transfer_exclusions": (
        "m_tcc_fifo_e2e_bound_head_transfer_exclusions"
    ),
}

MAX_SUFFIXES = {
    "h_bound": "m_tcc_configured_token_hold_bound_cycles",
    "g_bound": "m_tcc_configured_release_to_grant_bound_cycles",
    "a_bound": "m_tcc_configured_idle_head_to_grant_bound_cycles",
    "e2e_bound": "m_tcc_configured_fifo_e2e_bound_cycles",
    "max_a": "m_tcc_max_checked_idle_head_to_grant_cycles",
    "max_e2e": "m_tcc_max_checked_fifo_e2e_cycles",
}

FIELDS = [
    "cores", "validation", "commits", "aborts", "fifo_conservation",
    "h_bound", "g_bound", "a_bound", "formula_bound", "configured_bound",
    "max_idle_head_to_grant", "a_checks", "a_violations",
    "deadline_arms", "deadline_aborts", "deadline_conservation",
    "g_deadline_arms", "g_deadline_aborts", "g_deadline_conservation",
    "g_head_transfer_arms", "g_handoff_checks", "g_handoff_violations",
    "max_admission_to_terminal", "e2e_checks", "e2e_violations",
    "h_violations", "g_violations", "overflow_exclusions",
    "ordered_exclusions", "preadmission_exclusions",
    "test_gate_exclusions", "head_transfer_exclusions",
    "abort_exclusions", "commit_coverage",
]


def read_stats(path):
    result = []
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            fields = line.split()
            if len(fields) < 2:
                continue
            try:
                result.append((fields[0], float(fields[1])))
            except ValueError:
                pass
    return result


def aggregate(stats, suffix, maximum=False):
    values = [value for name, value in stats if name.endswith(suffix)]
    if not values:
        raise ValueError(f"stat suffix not found: {suffix}")
    value = max(values) if maximum else sum(values)
    return int(round(value))


def read_status(root):
    rows = {}
    with (root / "summary.tsv").open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            if row["mode"] == "fifo":
                rows[int(row["cores"])] = (
                    int(row["exit"]) == 0 and int(row["pass"]) == 1
                )
    return rows


def summarize(root):
    statuses = read_status(root)
    rows = []
    run_dirs = sorted(
        (path for path in root.glob("fifo_p*") if path.name[6:].isdigit()),
        key=lambda path: int(path.name[6:]),
    )
    for run_dir in run_dirs:
        cores = int(run_dir.name[6:])
        stats = read_stats(run_dir / "stats.txt")
        values = {
            key: aggregate(stats, suffix)
            for key, suffix in SUM_SUFFIXES.items()
        }
        values.update({
            key: aggregate(stats, suffix, maximum=True)
            for key, suffix in MAX_SUFFIXES.items()
        })
        formula = (
            (cores - 1) * (values["h_bound"] + values["g_bound"])
            + values["a_bound"] + values["h_bound"]
        )
        fifo_conservation = (
            values["enqueues"]
            == values["grants"] + values["cancellations"]
        )
        commit_exclusions = sum(values[key] for key in (
            "overflow_exclusions", "ordered_exclusions",
            "preadmission_exclusions", "test_gate_exclusions",
            "head_transfer_exclusions",
        ))
        commit_coverage = (
            values["e2e_checks"] + commit_exclusions == values["commits"]
        )
        deadline_conservation = (
            values["deadline_arms"]
            == values["deadline_met"] + values["deadline_demotions"]
            + values["deadline_cancellations"]
            + values["deadline_aborts"]
        )
        g_deadline_conservation = (
            values["g_deadline_arms"]
            == values["g_deadline_met"] + values["g_deadline_demotions"]
            + values["g_deadline_cancellations"]
            + values["g_deadline_aborts"]
        )
        passed = all((
            statuses.get(cores, False),
            values["aborts"] == 0,
            fifo_conservation,
            values["a_checks"] == values["a_samples"],
            values["a_violations"] == 0,
            values["deadline_aborts"] == 0,
            deadline_conservation,
            values["g_deadline_aborts"] == 0,
            g_deadline_conservation,
            values["g_handoff_violations"] == 0,
            values["h_violations"] == 0,
            values["g_violations"] == 0,
            values["e2e_violations"] == 0,
            values["e2e_bound"] == formula,
            values["max_a"] <= values["a_bound"],
            values["max_e2e"] <= values["e2e_bound"],
            commit_coverage,
        ))
        rows.append({
            "cores": cores,
            "validation": "PASS" if passed else "FAIL",
            "commits": values["commits"],
            "aborts": values["aborts"],
            "fifo_conservation": "PASS" if fifo_conservation else "FAIL",
            "h_bound": values["h_bound"],
            "g_bound": values["g_bound"],
            "a_bound": values["a_bound"],
            "formula_bound": formula,
            "configured_bound": values["e2e_bound"],
            "max_idle_head_to_grant": values["max_a"],
            "a_checks": values["a_checks"],
            "a_violations": values["a_violations"],
            "deadline_arms": values["deadline_arms"],
            "deadline_aborts": values["deadline_aborts"],
            "deadline_conservation": (
                "PASS" if deadline_conservation else "FAIL"
            ),
            "g_deadline_arms": values["g_deadline_arms"],
            "g_deadline_aborts": values["g_deadline_aborts"],
            "g_deadline_conservation": (
                "PASS" if g_deadline_conservation else "FAIL"
            ),
            "g_head_transfer_arms": values["g_head_transfer_arms"],
            "g_handoff_checks": values["g_handoff_checks"],
            "g_handoff_violations": values["g_handoff_violations"],
            "max_admission_to_terminal": values["max_e2e"],
            "e2e_checks": values["e2e_checks"],
            "e2e_violations": values["e2e_violations"],
            "h_violations": values["h_violations"],
            "g_violations": values["g_violations"],
            "overflow_exclusions": values["overflow_exclusions"],
            "ordered_exclusions": values["ordered_exclusions"],
            "preadmission_exclusions": values["preadmission_exclusions"],
            "test_gate_exclusions": values["test_gate_exclusions"],
            "head_transfer_exclusions": values["head_transfer_exclusions"],
            "abort_exclusions": values["abort_exclusions"],
            "commit_coverage": "PASS" if commit_coverage else "FAIL",
        })
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("result_root", type=Path)
    args = parser.parse_args()
    rows = summarize(args.result_root)
    writer = csv.DictWriter(sys.stdout, FIELDS, delimiter="\t")
    writer.writeheader()
    writer.writerows(rows)
    if not rows or any(row["validation"] != "PASS" for row in rows):
        raise SystemExit(1)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Summarize a 2/4/8/16-core SPLASH-3 TCC result directory as CSV."""

import csv
import re
import sys
from pathlib import Path


SUM_SUFFIXES = (
    "m_tm_begins",
    "m_tm_commits",
    "m_tm_aborts",
    "m_tm_conflict_aborts",
    "m_tm_remote_conflicts",
    "m_tm_commit_wait_cycles",
    "m_tm_commit_wait_transactions",
    "m_tcc_commit_retries",
    "m_tcc_commit_packets",
    "m_tcc_commit_packet_lines",
    "m_tcc_commit_packet_bytes",
    "m_tcc_read_overflows",
    "m_tcc_write_overflows",
    "m_tcc_network_waits",
)
MAX_SUFFIXES = (
    "m_tm_max_read_set_lines",
    "m_tm_max_write_buffer_bytes",
)


def read_stats(path: Path):
    scalar = {}
    summed = {name: 0.0 for name in SUM_SUFFIXES}
    maxima = {name: 0.0 for name in MAX_SUFFIXES}
    ipcs = []
    forwarded_data_bytes = 0.0
    forwarded_ctrl_bytes = 0.0

    for line in path.read_text().splitlines():
        fields = line.split()
        if len(fields) < 2:
            continue
        name, raw = fields[:2]
        try:
            value = float(raw)
        except ValueError:
            continue
        if name in ("simTicks", "simSeconds", "hostSeconds", "simInsts"):
            scalar[name] = value
        if re.fullmatch(r"system\.cpu\d+\.ipc", name):
            ipcs.append(value)
        for suffix in SUM_SUFFIXES:
            if name.endswith("." + suffix):
                summed[suffix] += value
        for suffix in MAX_SUFFIXES:
            if name.endswith("." + suffix):
                maxima[suffix] = max(maxima[suffix], value)
        if name.endswith(".total_data_msg_bytes"):
            forwarded_data_bytes += value
        if name.endswith(".total_ctrl_msg_bytes"):
            forwarded_ctrl_bytes += value

    return scalar | summed | maxima | {
        "sum_ipc": sum(ipcs),
        "avg_core_ipc": sum(ipcs) / len(ipcs) if ipcs else 0.0,
        "forwarded_data_bytes": forwarded_data_bytes,
        "forwarded_ctrl_bytes": forwarded_ctrl_bytes,
    }


def main():
    root = Path(sys.argv[1])
    rows = []
    for cores in (2, 4, 8, 16):
        stats = read_stats(root / f"p{cores}" / "stats.txt")
        stats["cores"] = cores
        rows.append(stats)

    p2_ticks = rows[0]["simTicks"]
    for row in rows:
        row["speedup_vs_p2"] = p2_ticks / row["simTicks"]
        row["efficiency_vs_p2"] = row["speedup_vs_p2"] / (row["cores"] / 2)
        commits = row["m_tm_commits"]
        aborts = row["m_tm_aborts"]
        row["abort_rate"] = aborts / (commits + aborts) if commits + aborts else 0.0
        waiters = row["m_tm_commit_wait_transactions"]
        row["avg_commit_wait_cycles"] = (
            row["m_tm_commit_wait_cycles"] / waiters if waiters else 0.0
        )

    fields = (
        "cores", "simTicks", "simInsts", "sum_ipc", "avg_core_ipc",
        "speedup_vs_p2", "efficiency_vs_p2", "m_tm_begins",
        "m_tm_commits", "m_tm_aborts", "m_tm_conflict_aborts",
        "abort_rate", "m_tm_remote_conflicts", "m_tcc_commit_retries",
        "avg_commit_wait_cycles", "m_tcc_commit_packets",
        "m_tcc_commit_packet_lines", "m_tcc_commit_packet_bytes",
        "m_tm_max_read_set_lines", "m_tm_max_write_buffer_bytes",
        "m_tcc_read_overflows", "m_tcc_write_overflows",
        "m_tcc_network_waits", "forwarded_data_bytes",
        "forwarded_ctrl_bytes", "hostSeconds",
    )
    writer = csv.DictWriter(sys.stdout, fieldnames=fields, extrasaction="ignore")
    writer.writeheader()
    writer.writerows(rows)


if __name__ == "__main__":
    main()

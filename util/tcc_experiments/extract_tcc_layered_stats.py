#!/usr/bin/env python3
"""Extract transaction, directory, network, and memory layers from stats.txt."""

import argparse
import pathlib


def read_stats(path):
    values = {}
    with open(path, encoding="utf-8") as stats:
        for line in stats:
            fields = line.split()
            if len(fields) < 2:
                continue
            try:
                values[fields[0]] = float(fields[1])
            except ValueError:
                continue
    return values


def total_suffix(values, suffix):
    return sum(value for key, value in values.items() if key.endswith(suffix))


def maximum_suffix(values, suffix):
    matches = [value for key, value in values.items() if key.endswith(suffix)]
    return max(matches, default=0.0)


def value(values, key):
    return values.get(key, 0.0)


def format_value(number):
    if number == int(number):
        return str(int(number))
    return f"{number:.6f}"


def extract(path, label):
    stats = read_stats(path)
    commits = total_suffix(stats, ".m_tm_commits")
    aborts = total_suffix(stats, ".m_tm_aborts")
    attempts = commits + aborts

    initial_writes = value(
        stats, "system.ruby.Directory_Controller.I.Write")
    merged_writes = value(
        stats, "system.ruby.Directory_Controller.W.Write")
    buffered_flushes = value(
        stats, "system.ruby.Directory_Controller.W.MemoryAckMore")
    logical_writes = initial_writes + merged_writes
    actual_compat_writes = initial_writes + buffered_flushes
    avoided_writes = max(0.0, logical_writes - actual_compat_writes)

    row = {
        "label": label,
        "sim_ticks": value(stats, "simTicks"),
        "host_seconds": value(stats, "hostSeconds"),
        "commits": commits,
        "aborts": aborts,
        "abort_rate_pct": 100.0 * aborts / attempts if attempts else 0.0,
        "max_commit_wait_cycles": maximum_suffix(
            stats, ".m_tm_max_commit_wait_cycles"),
        "commit_wait_cycles": total_suffix(
            stats, ".m_tm_commit_wait_cycles"),
        "commit_retries": total_suffix(
            stats, ".m_tcc_commit_retries"),
        "timestamp_max_wait_cycles": maximum_suffix(
            stats, ".m_tcc_timestamp_max_wait_cycles"),
        "collect_wait_cycles": total_suffix(
            stats, ".m_tcc_commit_data_wait_cycles"),
        "publish_wait_cycles": total_suffix(
            stats, ".m_tcc_commit_publish_wait_cycles"),
        "release_wait_cycles": total_suffix(
            stats, ".m_tcc_commit_release_wait_cycles"),
        "network_waits": total_suffix(
            stats, ".m_tcc_network_waits"),
        "commit_data_source_waits": total_suffix(
            stats, ".m_tcc_commit_data_source_waits"),
        "commit_packet_bytes": total_suffix(
            stats, ".m_tcc_commit_packet_bytes"),
        "dir_initial_writes": initial_writes,
        "dir_merged_writes": merged_writes,
        "dir_buffered_flushes": buffered_flushes,
        "dir_avoided_memory_writes": avoided_writes,
        "dir_coalesce_reduction_pct":
            100.0 * avoided_writes / logical_writes
            if logical_writes else 0.0,
        "dir_w_read_bypasses": value(
            stats, "system.ruby.Directory_Controller.W.Read"),
        "dir_w_residency_samples": value(
            stats,
            "system.ruby.dir_cntrl0.inTransLatHist.Write::samples"),
        "dir_w_residency_mean_cycles": value(
            stats,
            "system.ruby.dir_cntrl0.inTransLatHist.Write::mean"),
        "dir_w_residency_max_cycles": value(
            stats,
            "system.ruby.dir_cntrl0.inTransLatHist.Write::max_bucket"),
        "ruby_memory_messages": value(
            stats, "system.ruby.dir_cntrl0.requestToMemory.m_msg_count"),
        "dram_write_requests": value(
            stats, "system.mem_ctrls.writeReqs"),
        "dram_merged_write_bursts": value(
            stats, "system.mem_ctrls.mergedWrBursts"),
        "dram_average_write_queue_length": value(
            stats, "system.mem_ctrls.avgWrQLen"),
        "dram_max_latency_seconds": value(
            stats, "system.mem_ctrls.priorityMaxLatency"),
    }
    return row


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("stats", nargs="+", type=pathlib.Path)
    parser.add_argument(
        "--labels", nargs="*", help="Optional labels matching input order")
    args = parser.parse_args()
    if args.labels and len(args.labels) != len(args.stats):
        parser.error("--labels must match the number of stats files")

    rows = []
    for index, stats_path in enumerate(args.stats):
        label = (
            args.labels[index] if args.labels
            else stats_path.parent.name
        )
        rows.append(extract(stats_path, label))

    columns = list(rows[0])
    print("\t".join(columns))
    for row in rows:
        print("\t".join(
            row[column] if isinstance(row[column], str)
            else format_value(row[column])
            for column in columns
        ))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Report per-core and aggregate TCC commit-wait tail latency.

Percentiles are nearest-rank estimates derived from the fixed-width gem5
Distribution buckets.  The reported percentile value is the inclusive upper
bound of the bucket containing that rank.  The maximum is the exact scalar
recorded by TCCSequencer.
"""

import argparse
import collections
import math
import pathlib
import re


DIST_RE = re.compile(
    r"^(?P<prefix>.*\.l1_cntrl(?P<core>\d+)\.sequencer)\."
    r"m_tm_commit_wait_distribution::(?P<field>\S+)$"
)
BUCKET_RE = re.compile(r"^(?P<low>\d+)-(?P<high>\d+)$")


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


def collect_cores(values):
    cores = {}
    for key, count in values.items():
        match = DIST_RE.match(key)
        if not match:
            continue
        core = int(match.group("core"))
        entry = cores.setdefault(
            core,
            {
                "prefix": match.group("prefix"),
                "buckets": collections.defaultdict(float),
                "overflows": 0.0,
                "distribution_samples": 0.0,
            },
        )
        field = match.group("field")
        bucket = BUCKET_RE.match(field)
        if bucket:
            bounds = (int(bucket.group("low")), int(bucket.group("high")))
            entry["buckets"][bounds] += count
        elif field == "overflows":
            entry["overflows"] += count
        elif field == "samples":
            entry["distribution_samples"] = count

    for entry in cores.values():
        prefix = entry["prefix"]
        entry["transactions"] = values.get(
            prefix + ".m_tm_commit_wait_transactions", 0.0
        )
        entry["total_cycles"] = values.get(
            prefix + ".m_tm_commit_wait_cycles", 0.0
        )
        entry["max_cycles"] = values.get(
            prefix + ".m_tm_max_commit_wait_cycles", 0.0
        )
    return cores


def percentile_upper(entry, quantile):
    samples = int(entry["transactions"])
    if samples <= 0:
        return 0
    target = math.ceil(quantile * samples)
    cumulative = 0
    for (_, high), count in sorted(entry["buckets"].items()):
        cumulative += int(count)
        if cumulative >= target:
            return high
    # If the target is in the overflow bucket, the exact observed maximum is
    # a conservative upper bound for the requested percentile.
    if cumulative + int(entry["overflows"]) >= target:
        return int(entry["max_cycles"])
    raise ValueError("distribution contains fewer samples than wait counter")


def aggregate(cores):
    result = {
        "buckets": collections.defaultdict(float),
        "overflows": 0.0,
        "distribution_samples": 0.0,
        "transactions": 0.0,
        "total_cycles": 0.0,
        "max_cycles": 0.0,
    }
    for entry in cores.values():
        for bounds, count in entry["buckets"].items():
            result["buckets"][bounds] += count
        result["overflows"] += entry["overflows"]
        result["distribution_samples"] += entry["distribution_samples"]
        result["transactions"] += entry["transactions"]
        result["total_cycles"] += entry["total_cycles"]
        result["max_cycles"] = max(
            result["max_cycles"], entry["max_cycles"]
        )
    return result


def row(label, core, entry):
    transactions = int(entry["transactions"])
    distribution_samples = int(entry["distribution_samples"])
    return {
        "label": label,
        "core": core,
        "samples": transactions,
        "distribution_samples": distribution_samples,
        "samples_match": "PASS" if transactions == distribution_samples else "FAIL",
        "mean_cycles": (
            entry["total_cycles"] / transactions if transactions else 0.0
        ),
        "p95_bucket_upper_cycles": percentile_upper(entry, 0.95),
        "p99_bucket_upper_cycles": percentile_upper(entry, 0.99),
        "p999_bucket_upper_cycles": percentile_upper(entry, 0.999),
        "max_cycles_exact": int(entry["max_cycles"]),
        "overflow_samples": int(entry["overflows"]),
    }


def format_value(value):
    if isinstance(value, str):
        return value
    if isinstance(value, float) and not value.is_integer():
        return f"{value:.6f}"
    return str(int(value))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("stats", nargs="+", type=pathlib.Path)
    parser.add_argument(
        "--labels", nargs="*", help="optional labels matching input order"
    )
    args = parser.parse_args()
    if args.labels and len(args.labels) != len(args.stats):
        parser.error("--labels must match the number of stats files")

    rows = []
    for index, stats_path in enumerate(args.stats):
        label = args.labels[index] if args.labels else stats_path.parent.name
        cores = collect_cores(read_stats(stats_path))
        if not cores:
            raise SystemExit(
                f"{stats_path}: no m_tm_commit_wait_distribution statistics"
            )
        for core in sorted(cores):
            rows.append(row(label, core, cores[core]))
        rows.append(row(label, "all", aggregate(cores)))

    columns = list(rows[0])
    print("\t".join(columns))
    for result in rows:
        print("\t".join(format_value(result[column]) for column in columns))


if __name__ == "__main__":
    main()

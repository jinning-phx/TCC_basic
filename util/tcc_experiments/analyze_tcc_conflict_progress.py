#!/usr/bin/env python3
"""Aggregate per-sequencer TCC conflict-progress histograms from stats.txt.

The means are exact weighted means.  Percentiles are estimates obtained by
placing each gem5 histogram bucket at its midpoint; this limitation is stated
in the output so bucketed data is not presented as raw event samples.
"""

from __future__ import annotations

import argparse
import math
import re
from collections import defaultdict
from pathlib import Path


METRICS = (
    "m_tcc_first_conflict_age_cycles",
    "m_tcc_first_conflict_age_instructions",
    "m_tcc_conflict_recovery_cycles",
    "m_tcc_conflict_recovery_instructions",
    "m_tcc_conflict_final_retry_cycles",
    "m_tcc_conflict_final_retry_instructions",
    "m_tcc_conflict_estimated_remaining_cycles",
    "m_tcc_conflict_estimated_remaining_instructions",
    "m_tcc_conflict_estimated_progress_percent",
)

SCALARS = (
    "m_tm_commits",
    "m_tm_conflict_aborts",
    "m_tcc_conflict_progress_recovered_samples",
    "m_tcc_conflict_progress_repeated_aborts",
    "m_tcc_conflict_progress_censored_samples",
    "m_tcc_conflict_progress_proxy_clamps",
)

HIST_RE = re.compile(
    r"^(?P<object>\S+)\.(?P<metric>m_tcc_\S+?)::(?P<field>\S+)\s+"
    r"(?P<value>[-+0-9.eE]+)"
)
SCALAR_RE = re.compile(
    r"^(?P<object>\S+)\.(?P<metric>m_(?:tm|tcc)_\S+)\s+"
    r"(?P<value>[-+0-9.eE]+)"
)
BUCKET_RE = re.compile(r"^(?P<low>\d+)(?:-(?P<high>\d+))?$")


def weighted_percentile(points: list[tuple[float, int]], fraction: float) -> float:
    total = sum(count for _, count in points)
    if total == 0:
        return math.nan
    target = fraction * total
    cumulative = 0
    for midpoint, count in sorted(points):
        cumulative += count
        if cumulative >= target:
            return midpoint
    return max(midpoint for midpoint, _ in points)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("stats", type=Path)
    args = parser.parse_args()

    hist: dict[str, dict[str, dict[str, float]]] = defaultdict(
        lambda: defaultdict(dict)
    )
    buckets: dict[str, list[tuple[float, int]]] = defaultdict(list)
    scalar_totals = defaultdict(float)

    for line in args.stats.read_text(encoding="utf-8").splitlines():
        match = HIST_RE.match(line)
        if match and match.group("metric") in METRICS:
            obj = match.group("object")
            metric = match.group("metric")
            field = match.group("field")
            value = float(match.group("value"))
            hist[metric][obj][field] = value
            bucket = BUCKET_RE.match(field)
            if bucket:
                low = int(bucket.group("low"))
                high = int(bucket.group("high") or low)
                buckets[metric].append(((low + high) / 2.0, int(value)))
            continue

        match = SCALAR_RE.match(line)
        if match and match.group("metric") in SCALARS:
            scalar_totals[match.group("metric")] += float(match.group("value"))

    print("metric\tsamples\tmean\tp50_approx\tp90_approx\tp95_approx")
    means: dict[str, float] = {}
    for metric in METRICS:
        samples = sum(values.get("samples", 0) for values in hist[metric].values())
        weighted_sum = sum(
            values.get("samples", 0) * values.get("mean", 0)
            for values in hist[metric].values()
        )
        mean = weighted_sum / samples if samples else math.nan
        means[metric] = mean
        percentiles = [weighted_percentile(buckets[metric], q) for q in (0.5, 0.9, 0.95)]
        print(
            f"{metric}\t{int(samples)}\t{mean:.6f}\t"
            + "\t".join(f"{value:.1f}" for value in percentiles)
        )

    print("\nscalar\ttotal")
    for metric in SCALARS:
        print(f"{metric}\t{scalar_totals[metric]:.0f}")

    print("\nmetadata\tvalue")
    print("percentile_method\tgem5_bucket_midpoint_approximation")
    print("remaining_distance_method\tpaired_final_successful_retry_proxy")


if __name__ == "__main__":
    main()

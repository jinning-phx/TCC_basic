#!/usr/bin/env python3
"""Project concrete gem5 TCC_TRACE records into the abstract TCC history."""

import argparse
import json
import re
import sys
from collections import Counter
from pathlib import Path

TRACE_RE = re.compile(
    r"^\s*(?P<tick>\d+):\s+(?P<component>[^:]+):\s+"
    r"TCC_TRACE\s+(?P<payload>\{.*\})\s*$"
)
COMPONENT_RE = re.compile(r"(?:^|\.)l1_cntrl(?P<core>\d+)\.sequencer$")
EVENT_FIELDS = {
    "NON_TX_STORE": ("addr", "value"),
    "BEGIN": (),
    "LOAD": ("addr", "value"),
    "STORE": ("addr", "value"),
    "COMMIT_START": (),
    "COMMIT_COLLECT": ("order", "line"),
    "COMMIT_COLLECT_ACK": ("order", "line"),
    "COMMIT_PUBLISH": ("order", "line", "recipients"),
    "COMMIT_INSTALL_ACK": ("order", "line"),
    "COMMIT_PUBLISH_ACK": ("order", "line"),
    "COMMIT_LINEARIZE": ("order",),
    "COMMIT_RELEASE": ("order", "line"),
    "COMMIT_RELEASE_ACK": ("order", "line"),
    "COMMIT_END": (),
    "ABORT": ("reason",),
}
DIAGNOSTIC_EVENTS = {
    "EXECUTION_DEADLINE_ABORT",
    "FIFO_HANDOFF_DEADLINE_ABORT",
    "FIFO_IDLE_HEAD_DEADLINE_ABORT",
    "OVERFLOW_WRITE_ACK",
    "OVERFLOW_WRITE_SENT",
    "PREP_BUDGET_ABORT",
    "PREP_READY",
    "PREP_RETRY",
    "PRETOKEN_TEST_PAUSE",
    "PRETOKEN_TEST_RELEASE",
    "RETRY_GAP_DEADLINE_MISS",
    "TERMINAL_PRETOKEN_DEADLINE_ABORT",
}
DATA_EVENTS = {"LOAD", "STORE", "NON_TX_STORE"}
NON_TRANSACTION_EVENTS = {"NON_TX_STORE"}


class ProjectionError(Exception):
    pass


def parse_range(value):
    try:
        start_text, end_text = value.split(":", 1)
        start, end = int(start_text, 0), int(end_text, 0)
    except ValueError as error:
        raise argparse.ArgumentTypeError("range must be START:END") from error
    if start >= end:
        raise argparse.ArgumentTypeError("range START must be below END")
    return start, end


def integer(event, key, line_number):
    value = event.get(key)
    try:
        if isinstance(value, str):
            return int(value, 0)
        if isinstance(value, int) and not isinstance(value, bool):
            return value
    except ValueError as error:
        raise ProjectionError(
            f"line {line_number}: field {key} is not an integer"
        ) from error
    raise ProjectionError(f"line {line_number}: missing/integer field {key}")


def tracked(address, ranges):
    return not ranges or any(start <= address < end for start, end in ranges)


def project(lines, tracked_ranges=None, check_component=True):
    ranges = tracked_ranges or []
    projected = []
    counts = Counter()
    cores = set()
    first_tick = None
    last_tick = None
    concrete_events = 0
    dropped_data_events = 0
    ignored_diagnostic_events = 0
    diagnostic_counts = Counter()

    for line_number, line in enumerate(lines, 1):
        if "TCC_TRACE" not in line:
            continue
        match = TRACE_RE.match(line.rstrip("\n"))
        if not match:
            raise ProjectionError(
                f"line {line_number}: malformed concrete TCC_TRACE record"
            )

        tick = int(match.group("tick"))
        if last_tick is not None and tick < last_tick:
            raise ProjectionError(
                f"line {line_number}: tick {tick} precedes {last_tick}"
            )
        if first_tick is None:
            first_tick = tick
        last_tick = tick

        try:
            event = json.loads(match.group("payload"))
        except json.JSONDecodeError as error:
            raise ProjectionError(
                f"line {line_number}: invalid TCC_TRACE JSON: {error}"
            ) from error
        if not isinstance(event, dict):
            raise ProjectionError(
                f"line {line_number}: payload is not an object"
            )

        kind = event.get("event")
        if kind not in EVENT_FIELDS and kind not in DIAGNOSTIC_EVENTS:
            raise ProjectionError(
                f"line {line_number}: unknown event {kind!r}"
            )
        core = integer(event, "core", line_number)
        if core < 0:
            raise ProjectionError(
                f"line {line_number}: invalid core identifier"
            )

        if check_component:
            component = COMPONENT_RE.search(match.group("component"))
            if component is None:
                raise ProjectionError(
                    f"line {line_number}: TCC trace did not originate from an "
                    "L1 sequencer"
                )
            component_core = int(component.group("core"))
            if component_core != core:
                raise ProjectionError(
                    f"line {line_number}: component core {component_core} "
                    f"does not match payload core {core}"
                )

        concrete_events += 1
        cores.add(core)
        if kind in DIAGNOSTIC_EVENTS:
            ignored_diagnostic_events += 1
            diagnostic_counts[kind] += 1
            continue

        tx = None
        if kind not in NON_TRANSACTION_EVENTS:
            tx = integer(event, "tx", line_number)
            if tx <= 0:
                raise ProjectionError(
                    f"line {line_number}: invalid transaction identifier"
                )

        abstract = {"event": kind, "core": core}
        if tx is not None:
            abstract["tx"] = tx
        for field in EVENT_FIELDS[kind]:
            if field == "reason":
                reason = event.get(field)
                if not isinstance(reason, str) or not reason:
                    raise ProjectionError(
                        f"line {line_number}: missing/string field reason"
                    )
                abstract[field] = reason
            else:
                abstract[field] = integer(event, field, line_number)
        if kind in DATA_EVENTS and "paddr" in event:
            abstract["paddr"] = integer(event, "paddr", line_number)

        counts[kind] += 1
        if kind in DATA_EVENTS and not tracked(abstract["addr"], ranges):
            dropped_data_events += 1
            continue
        projected.append(abstract)

    if concrete_events == 0:
        raise ProjectionError("no TCC_TRACE records found")

    summary = {
        "concrete_events": concrete_events,
        "projected_events": len(projected),
        "dropped_data_events": dropped_data_events,
        "ignored_diagnostic_events": ignored_diagnostic_events,
        "first_tick": first_tick,
        "last_tick": last_tick,
        "cores": sorted(cores),
        "event_counts": dict(sorted(counts.items())),
        "diagnostic_event_counts": dict(sorted(diagnostic_counts.items())),
    }
    return projected, summary


def verify_stats(lines, summary):
    suffixes = {
        "m_tm_begins": ("BEGIN",),
        "m_tm_commits": ("COMMIT_LINEARIZE", "COMMIT_END"),
        "m_tm_aborts": ("ABORT",),
        "m_tcc_commit_data_messages": (
            "COMMIT_COLLECT",
            "COMMIT_PUBLISH",
            "COMMIT_RELEASE",
        ),
        "m_tcc_commit_data_acks": ("COMMIT_COLLECT_ACK",),
        "m_tcc_commit_install_acks": ("COMMIT_INSTALL_ACK",),
        "m_tcc_commit_publish_acks": ("COMMIT_PUBLISH_ACK",),
        "m_tcc_commit_release_acks": ("COMMIT_RELEASE_ACK",),
    }
    stats = {suffix: 0 for suffix in suffixes}
    for line in lines:
        fields = line.split()
        if len(fields) < 2:
            continue
        for suffix in suffixes:
            if fields[0].endswith(suffix):
                try:
                    stats[suffix] += int(float(fields[1]))
                except ValueError as error:
                    raise ProjectionError(
                        f"invalid stats value for {fields[0]}"
                    ) from error
    if not any(stats.values()):
        raise ProjectionError("no TCC transaction counters found in stats")
    mismatches = []
    for suffix, events in suffixes.items():
        for event in events:
            observed = summary["event_counts"].get(event, 0)
            if observed != stats[suffix]:
                mismatches.append(
                    f"{event}: trace={observed} stats={stats[suffix]}"
                )
    if mismatches:
        raise ProjectionError("trace/stats mismatch: " + "; ".join(mismatches))
    summary["stats_counts"] = stats
    summary["stats_verified"] = True


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("debug_log", type=Path)
    parser.add_argument("abstract_trace", type=Path)
    parser.add_argument(
        "--address-range",
        action="append",
        type=parse_range,
        help="retain LOAD/STORE bytes in START:END (repeatable)",
    )
    parser.add_argument("--summary-json", type=Path)
    parser.add_argument(
        "--stats",
        type=Path,
        help="cross-check transaction and commit-phase counters",
    )
    parser.add_argument("--no-component-check", action="store_true")
    args = parser.parse_args()

    try:
        with args.debug_log.open(errors="replace") as source:
            events, summary = project(
                source,
                tracked_ranges=args.address_range,
                check_component=not args.no_component_check,
            )
        if args.stats:
            with args.stats.open(errors="replace") as stats_source:
                verify_stats(stats_source, summary)
        args.abstract_trace.parent.mkdir(parents=True, exist_ok=True)
        with args.abstract_trace.open("w") as output:
            for event in events:
                output.write(json.dumps(event, separators=(",", ":")) + "\n")
        if args.summary_json:
            args.summary_json.parent.mkdir(parents=True, exist_ok=True)
            args.summary_json.write_text(json.dumps(summary, indent=2) + "\n")
    except (OSError, ProjectionError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    print(
        "PASS: "
        f"concrete={summary['concrete_events']} "
        f"projected={summary['projected_events']} "
        f"dropped={summary['dropped_data_events']} "
        f"ignored_diagnostics={summary['ignored_diagnostic_events']} "
        f"cores={len(summary['cores'])}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

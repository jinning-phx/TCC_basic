#!/usr/bin/env python3
"""Compare declared TCC SLICC transitions with ProtocolTrace observations."""

import argparse
from collections import Counter
import json
import re
from pathlib import Path


CLASSIFICATIONS = {
    "observed_reachable",
    "reachable_uncovered",
    "defensive_unproven",
    "topology_unreachable",
    "redundant",
}


def split_args(text):
    parts, current, depth = [], [], 0
    for char in text:
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
        if char == "," and depth == 0:
            parts.append("".join(current).strip())
            current = []
        else:
            current.append(char)
    parts.append("".join(current).strip())
    return parts


def expand_set(text):
    text = text.strip()
    if text.startswith("{") and text.endswith("}"):
        return [item.strip() for item in text[1:-1].split(",")]
    return [text]


def declared_transitions(path):
    text = Path(path).read_text()
    transitions = set()
    for match in re.finditer(r"transition\s*\((.*?)\)\s*\{", text, re.S):
        args = split_args(match.group(1))
        if len(args) not in (2, 3):
            raise ValueError(f"unexpected transition arguments: {args}")
        states = expand_set(args[0])
        events = expand_set(args[1])
        next_states = expand_set(args[2]) if len(args) == 3 else None
        for state in states:
            for event in events:
                if next_states is None:
                    transitions.add((state, event, state))
                elif len(next_states) == 1:
                    transitions.add((state, event, next_states[0]))
                elif len(next_states) == len(states):
                    transitions.add(
                        (state, event, next_states[states.index(state)])
                    )
                else:
                    raise ValueError("ambiguous next-state expansion")
    return transitions


TRACE_RE = re.compile(
    r"^\s*\d+\s+\d+\s+(L1Cache|Directory)\s+"
    r"(\w+)\s+(\w+)>(\w+)"
)


def observed_transitions(paths):
    result = {"L1Cache": set(), "Directory": set()}
    for path in paths:
        for line in Path(path).read_text(errors="replace").splitlines():
            match = TRACE_RE.match(line)
            if match:
                machine, event, state, next_state = match.groups()
                result[machine].add((state, event, next_state))
    return result


def row(item):
    state, event, next_state = item
    return f"{state} + {event} -> {next_state}"


def load_classifications(path):
    raw = json.loads(Path(path).read_text())
    result = {}
    for machine, entries in raw["machines"].items():
        mapped = {}
        for entry in entries:
            key = (entry["state"], entry["event"], entry["next_state"])
            if key in mapped:
                raise ValueError(f"duplicate classification: {machine} {row(key)}")
            if entry["classification"] not in CLASSIFICATIONS:
                raise ValueError(
                    f"unknown classification {entry['classification']}: "
                    f"{machine} {row(key)}"
                )
            mapped[key] = entry
        result[machine] = mapped
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--l1", type=Path, required=True)
    parser.add_argument("--directory", type=Path, required=True)
    parser.add_argument("--trace", type=Path, action="append", default=[])
    parser.add_argument("--trace-root", type=Path, action="append", default=[])
    parser.add_argument("--classification", type=Path)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()

    traces = list(args.trace)
    for root in args.trace_root:
        traces.extend(root.rglob("protocol.log"))

    declared = {
        "L1Cache": declared_transitions(args.l1),
        "Directory": declared_transitions(args.directory),
    }
    observed = observed_transitions(traces)
    classifications = (
        load_classifications(args.classification)
        if args.classification else None
    )
    payload = {}
    classification_errors = []

    for machine in ("L1Cache", "Directory"):
        missing = declared[machine] - observed[machine]
        unexpected = observed[machine] - declared[machine]
        payload[machine] = {
            "declared": len(declared[machine]),
            "observed": len(observed[machine] & declared[machine]),
            "missing": [row(item) for item in sorted(missing)],
            "unexpected": [row(item) for item in sorted(unexpected)],
        }
        print(
            f"{machine}: observed "
            f"{payload[machine]['observed']}/{payload[machine]['declared']}"
        )
        for item in payload[machine]["missing"]:
            print(f"  MISSING {item}")
        for item in payload[machine]["unexpected"]:
            print(f"  UNEXPECTED {item}")

        if classifications is not None:
            mapped = classifications.get(machine, {})
            absent = declared[machine] - set(mapped)
            extra = set(mapped) - declared[machine]
            for item in sorted(absent):
                classification_errors.append(
                    f"{machine}: unclassified {row(item)}"
                )
            for item in sorted(extra):
                classification_errors.append(
                    f"{machine}: classification not declared {row(item)}"
                )

            counts = Counter(
                entry["classification"]
                for key, entry in mapped.items()
                if key in declared[machine]
            )
            payload[machine]["classification_counts"] = dict(sorted(counts.items()))
            print(
                f"  CLASSIFIED "
                + " ".join(f"{name}={count}" for name, count in sorted(counts.items()))
            )

            if traces:
                for item in sorted(declared[machine]):
                    if item not in mapped:
                        continue
                    label = mapped[item]["classification"]
                    was_observed = item in observed[machine]
                    if was_observed and label != "observed_reachable":
                        classification_errors.append(
                            f"{machine}: observed but labelled {label}: {row(item)}"
                        )
                    if not was_observed and label == "observed_reachable":
                        classification_errors.append(
                            f"{machine}: labelled observed but absent: {row(item)}"
                        )

    if classification_errors:
        print("CLASSIFICATION ERRORS:")
        for error in classification_errors:
            print(f"  {error}")
    payload["classification_errors"] = classification_errors

    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(payload, indent=2) + "\n")

    has_unexpected = any(
        payload[m]["unexpected"] for m in ("L1Cache", "Directory")
    )
    return 1 if has_unexpected or classification_errors else 0


if __name__ == "__main__":
    raise SystemExit(main())

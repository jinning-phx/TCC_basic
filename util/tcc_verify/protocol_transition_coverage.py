#!/usr/bin/env python3
"""Compare declared TCC SLICC transitions with ProtocolTrace observations."""

import argparse
import json
import re
from pathlib import Path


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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--l1", type=Path, required=True)
    parser.add_argument("--directory", type=Path, required=True)
    parser.add_argument("--trace", type=Path, action="append", default=[])
    parser.add_argument("--trace-root", type=Path, action="append", default=[])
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
    payload = {}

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

    if args.json:
        args.json.write_text(json.dumps(payload, indent=2) + "\n")

    return 1 if any(payload[m]["unexpected"] for m in payload) else 0


if __name__ == "__main__":
    raise SystemExit(main())

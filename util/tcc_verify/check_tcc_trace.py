#!/usr/bin/env python3
"""Check a small JSON-lines TCC history against the abstract TCC contract."""

import argparse
import json
import sys
from dataclasses import dataclass, field
from pathlib import Path


class TraceError(Exception):
    pass


@dataclass
class Transaction:
    core: int
    tx: int
    state: str = "executing"
    reads: dict[int, int] = field(default_factory=dict)
    writes: dict[int, int] = field(default_factory=dict)
    must_abort: bool = False
    order: int | None = None
    collect_sent: set[int] = field(default_factory=set)
    collect_acked: set[int] = field(default_factory=set)
    publish_recipients: dict[int, int] = field(default_factory=dict)
    install_acked: set[int] = field(default_factory=set)
    publish_acked: dict[int, int] = field(default_factory=dict)
    release_sent: set[int] = field(default_factory=set)
    release_acked: set[int] = field(default_factory=set)


class Checker:
    def __init__(self, initial: dict[int, int], infer_initial=False,
                 tracked_ranges=None):
        self.memory = dict(initial)
        self.tracked_ranges = tracked_ranges
        self.infer_initial = infer_initial
        self.active: dict[int, Transaction] = {}
        self.terminal: set[tuple[int, int]] = set()
        self.commit_order: list[tuple[int, int]] = []
        self.last_commit_order = 0
        self.events = 0

    def _tracked(self, address):
        if self.tracked_ranges is None:
            return True
        return any(start <= address < end
                   for start, end in self.tracked_ranges)

    @staticmethod
    def _integer(event, key):
        value = event.get(key)
        if isinstance(value, str):
            return int(value, 0)
        if isinstance(value, int):
            return value
        raise TraceError(f"missing/integer field {key}")

    def _current(self, event):
        core = self._integer(event, "core")
        tx = self._integer(event, "tx")
        current = self.active.get(core)
        if current is None or current.tx != tx:
            raise TraceError(f"core {core} tx {tx}: no matching active transaction")
        return current

    def _phase_identity(self, event, tx):
        order = self._integer(event, "order")
        line = self._integer(event, "line")
        if order <= 0 or line < 0:
            raise TraceError("commit phase has invalid order/line")
        if tx.order is None:
            tx.order = order
        elif tx.order != order:
            raise TraceError(
                f"core {tx.core} tx {tx.tx}: phase order {order} "
                f"does not match {tx.order}"
            )
        return line

    def consume(self, event):
        self.events += 1
        kind = event.get("event")
        core = self._integer(event, "core")

        if kind == "NON_TX_STORE":
            if core in self.active:
                raise TraceError(
                    f"core {core}: nontransactional store while transaction active"
                )
            address = self._integer(event, "addr")
            if not self._tracked(address):
                return
            value = self._integer(event, "value")
            if not 0 <= value <= 255:
                raise TraceError(
                    "nontransactional store byte value outside [0,255]"
                )
            self.memory[address] = value
            for other in self.active.values():
                if address in other.reads:
                    other.must_abort = True
            return

        txid = self._integer(event, "tx")
        key = (core, txid)

        if kind == "BEGIN":
            if core in self.active:
                raise TraceError(f"core {core}: nested/overlapping BEGIN")
            if key in self.terminal:
                raise TraceError(f"{key}: transaction identifier reused")
            self.active[core] = Transaction(core, txid)
            return

        tx = self._current(event)

        if kind == "STORE":
            address = self._integer(event, "addr")
            if not self._tracked(address):
                return
            value = self._integer(event, "value")
            if not 0 <= value <= 255:
                raise TraceError(f"{key}: byte value outside [0,255]")
            tx.writes[address] = value
            return

        if kind == "LOAD":
            address = self._integer(event, "addr")
            if not self._tracked(address):
                return
            observed = self._integer(event, "value")
            if address in tx.writes:
                expected = tx.writes[address]
            elif address in self.memory:
                expected = self.memory[address]
            elif self.infer_initial:
                self.memory[address] = observed
                expected = observed
            else:
                raise TraceError(
                    f"{key}: address {address:#x} has no initial committed value"
                )
            if observed != expected:
                raise TraceError(
                    f"{key}: LOAD {address:#x} observed {observed}, expected {expected}"
                )
            tx.reads[address] = observed
            return

        if kind == "COMMIT_START":
            if tx.state != "executing":
                raise TraceError(f"{key}: duplicate/illegal COMMIT_START")
            tx.state = "commit_wait"
            return

        if kind == "COMMIT_COLLECT":
            if tx.state != "commit_wait" or tx.publish_recipients:
                raise TraceError(f"{key}: collect outside collect phase")
            line = self._phase_identity(event, tx)
            if line in tx.collect_sent:
                raise TraceError(f"{key}: duplicate collect for line {line:#x}")
            tx.collect_sent.add(line)
            return

        if kind == "COMMIT_COLLECT_ACK":
            if tx.state != "commit_wait":
                raise TraceError(f"{key}: collect ACK outside commit wait")
            line = self._phase_identity(event, tx)
            if line not in tx.collect_sent:
                raise TraceError(f"{key}: collect ACK before send for {line:#x}")
            if line in tx.collect_acked:
                raise TraceError(f"{key}: duplicate collect ACK for {line:#x}")
            tx.collect_acked.add(line)
            return

        if kind == "COMMIT_PUBLISH":
            if tx.state != "commit_wait":
                raise TraceError(f"{key}: publish outside commit wait")
            line = self._phase_identity(event, tx)
            if tx.collect_sent != tx.collect_acked:
                raise TraceError(f"{key}: publish before collect barrier")
            if line not in tx.collect_sent:
                raise TraceError(f"{key}: publish without collect for {line:#x}")
            if line in tx.publish_recipients:
                raise TraceError(f"{key}: duplicate publish for {line:#x}")
            recipients = self._integer(event, "recipients")
            if recipients < 0:
                raise TraceError(f"{key}: negative publish recipient count")
            tx.publish_recipients[line] = recipients
            tx.publish_acked[line] = 0
            return

        if kind == "COMMIT_INSTALL_ACK":
            if tx.state != "commit_wait":
                raise TraceError(f"{key}: install ACK outside commit wait")
            line = self._phase_identity(event, tx)
            if line not in tx.publish_recipients:
                raise TraceError(f"{key}: install ACK before publish for {line:#x}")
            if line in tx.install_acked:
                raise TraceError(f"{key}: duplicate install ACK for {line:#x}")
            tx.install_acked.add(line)
            return

        if kind == "COMMIT_PUBLISH_ACK":
            if tx.state != "commit_wait":
                raise TraceError(f"{key}: publish ACK outside commit wait")
            line = self._phase_identity(event, tx)
            if line not in tx.publish_recipients:
                raise TraceError(f"{key}: publish ACK before send for {line:#x}")
            received = tx.publish_acked[line]
            expected = tx.publish_recipients[line]
            if received >= expected:
                raise TraceError(f"{key}: excess publish ACK for {line:#x}")
            tx.publish_acked[line] = received + 1
            return

        if kind == "ABORT":
            if tx.state == "linearized":
                raise TraceError(f"{key}: abort after commit linearization")
            if tx.collect_sent:
                raise TraceError(f"{key}: abort after collect began")
            if key in self.terminal:
                raise TraceError(f"{key}: duplicate terminal event")
            self.terminal.add(key)
            del self.active[core]
            return

        if kind == "COMMIT_LINEARIZE":
            if tx.state != "commit_wait":
                raise TraceError(
                    f"{key}: COMMIT_LINEARIZE without COMMIT_START"
                )
            if tx.must_abort:
                raise TraceError(f"{key}: stale/conflicting transaction committed")
            order = self._integer(event, "order")
            if tx.order is not None and tx.order != order:
                raise TraceError(
                    f"{key}: linearization order {order} does not match "
                    f"phase order {tx.order}"
                )
            tx.order = order
            if tx.writes and not tx.collect_sent:
                raise TraceError(f"{key}: writes linearized without collect")
            if tx.collect_sent:
                lines = tx.collect_sent
                if tx.collect_acked != lines:
                    raise TraceError(f"{key}: linearize before collect barrier")
                if set(tx.publish_recipients) != lines:
                    raise TraceError(f"{key}: linearize before all publishes")
                if tx.install_acked != lines:
                    raise TraceError(f"{key}: linearize before all install ACKs")
                for line, expected in tx.publish_recipients.items():
                    if tx.publish_acked[line] != expected:
                        raise TraceError(
                            f"{key}: linearize before publish ACKs for "
                            f"{line:#x}"
                        )
            if order <= self.last_commit_order:
                raise TraceError(
                    f"{key}: commit order {order} does not follow "
                    f"{self.last_commit_order}"
                )

            written = set(tx.writes)
            for other in self.active.values():
                if other is tx:
                    continue
                if written.intersection(other.reads):
                    other.must_abort = True

            self.memory.update(tx.writes)
            self.commit_order.append(key)
            self.last_commit_order = order
            tx.state = "linearized"
            return

        if kind == "COMMIT_RELEASE":
            if tx.state != "linearized":
                raise TraceError(f"{key}: release before linearization")
            line = self._phase_identity(event, tx)
            if line not in tx.publish_recipients:
                raise TraceError(f"{key}: release without publish for {line:#x}")
            if line in tx.release_sent:
                raise TraceError(f"{key}: duplicate release for {line:#x}")
            tx.release_sent.add(line)
            return

        if kind == "COMMIT_RELEASE_ACK":
            if tx.state != "linearized":
                raise TraceError(f"{key}: release ACK before linearization")
            line = self._phase_identity(event, tx)
            if line not in tx.release_sent:
                raise TraceError(f"{key}: release ACK before send for {line:#x}")
            if line in tx.release_acked:
                raise TraceError(f"{key}: duplicate release ACK for {line:#x}")
            tx.release_acked.add(line)
            return

        if kind == "COMMIT_END":
            if tx.state != "linearized":
                raise TraceError(f"{key}: COMMIT_END before linearization")
            if key in self.terminal:
                raise TraceError(f"{key}: duplicate terminal event")
            lines = set(tx.publish_recipients)
            if tx.release_sent != lines or tx.release_acked != lines:
                raise TraceError(f"{key}: COMMIT_END before release barrier")
            self.terminal.add(key)
            del self.active[core]
            return

        raise TraceError(f"unknown event {kind!r}")

    def finish(self, allow_active=False):
        if self.active and not allow_active:
            live = sorted((core, tx.tx) for core, tx in self.active.items())
            raise TraceError(f"trace ended with active transactions: {live}")


def load_memory(path):
    if path is None:
        return {}
    raw = json.loads(Path(path).read_text())
    return {int(key, 0): int(value) for key, value in raw.items()}


def parse_range(value):
    try:
        start_text, end_text = value.split(":", 1)
        start, end = int(start_text, 0), int(end_text, 0)
    except ValueError as error:
        raise argparse.ArgumentTypeError("range must be START:END") from error
    if start >= end:
        raise argparse.ArgumentTypeError("range START must be below END")
    return start, end


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("trace", type=Path)
    parser.add_argument("--initial-memory", type=Path, required=True)
    parser.add_argument("--expected-memory", type=Path)
    parser.add_argument("--infer-initial", action="store_true")
    parser.add_argument("--address-range", action="append", type=parse_range,
                        help="check only bytes in START:END (repeatable)")
    parser.add_argument("--allow-active-at-end", action="store_true")
    args = parser.parse_args()

    checker = Checker(load_memory(args.initial_memory), args.infer_initial,
                      args.address_range)
    try:
        for line_number, line in enumerate(args.trace.read_text().splitlines(), 1):
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            try:
                event = json.loads(line)
                checker.consume(event)
            except (json.JSONDecodeError, TraceError, ValueError) as error:
                raise TraceError(f"line {line_number}: {error}") from error
        checker.finish(args.allow_active_at_end)
        if args.expected_memory:
            expected = load_memory(args.expected_memory)
            if checker.memory != expected:
                raise TraceError(
                    f"final memory mismatch: got={checker.memory}, expected={expected}"
                )
    except TraceError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    print(
        f"PASS: events={checker.events} commits={len(checker.commit_order)} "
        f"terminal={len(checker.terminal)}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

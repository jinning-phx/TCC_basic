#!/usr/bin/env python3
import unittest

from check_tcc_trace import Checker, TraceError


def phase_to_linearize(core, tx, line, order, recipients=0):
    events = [
        {"event": "COMMIT_COLLECT", "core": core, "tx": tx,
         "order": order, "line": line},
        {"event": "COMMIT_COLLECT_ACK", "core": core, "tx": tx,
         "order": order, "line": line},
        {"event": "COMMIT_PUBLISH", "core": core, "tx": tx,
         "order": order, "line": line, "recipients": recipients},
        {"event": "COMMIT_INSTALL_ACK", "core": core, "tx": tx,
         "order": order, "line": line},
    ]
    events.extend(
        {"event": "COMMIT_PUBLISH_ACK", "core": core, "tx": tx,
         "order": order, "line": line}
        for _ in range(recipients)
    )
    events.append(
        {"event": "COMMIT_LINEARIZE", "core": core, "tx": tx,
         "order": order}
    )
    return events


def phase_after_linearize(core, tx, line, order):
    return [
        {"event": "COMMIT_RELEASE", "core": core, "tx": tx,
         "order": order, "line": line},
        {"event": "COMMIT_RELEASE_ACK", "core": core, "tx": tx,
         "order": order, "line": line},
        {"event": "COMMIT_END", "core": core, "tx": tx},
    ]


class CheckerTest(unittest.TestCase):
    def test_nontransactional_store_forces_stale_reader_to_abort(self):
        c = Checker({0x1000: 0})
        events = [
            {"event": "BEGIN", "core": 0, "tx": 1},
            {"event": "LOAD", "core": 0, "tx": 1,
             "addr": 0x1000, "value": 0},
            {"event": "NON_TX_STORE", "core": 1,
             "addr": 0x1000, "value": 7},
            {"event": "ABORT", "core": 0, "tx": 1,
             "reason": "RAW"},
            {"event": "BEGIN", "core": 0, "tx": 2},
            {"event": "LOAD", "core": 0, "tx": 2,
             "addr": 0x1000, "value": 7},
            {"event": "COMMIT_START", "core": 0, "tx": 2},
            {"event": "COMMIT_LINEARIZE", "core": 0, "tx": 2,
             "order": 1},
            {"event": "COMMIT_END", "core": 0, "tx": 2},
        ]
        for event in events:
            c.consume(event)
        c.finish()
        self.assertEqual(c.memory[0x1000], 7)

    def test_stale_commit_after_nontransactional_store_is_rejected(self):
        c = Checker({0x1000: 0})
        for event in (
            {"event": "BEGIN", "core": 0, "tx": 1},
            {"event": "LOAD", "core": 0, "tx": 1,
             "addr": 0x1000, "value": 0},
            {"event": "NON_TX_STORE", "core": 1,
             "addr": 0x1000, "value": 7},
            {"event": "COMMIT_START", "core": 0, "tx": 1},
        ):
            c.consume(event)
        with self.assertRaises(TraceError):
            c.consume({
                "event": "COMMIT_LINEARIZE", "core": 0, "tx": 1,
                "order": 1,
            })

    def test_nontransactional_store_from_active_core_is_rejected(self):
        c = Checker({0x1000: 0})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        with self.assertRaises(TraceError):
            c.consume({
                "event": "NON_TX_STORE", "core": 0,
                "addr": 0x1000, "value": 7,
            })

    def test_valid_abort_and_retry(self):
        c = Checker({0x1000: 0})
        events = [
            {"event": "BEGIN", "core": 0, "tx": 1},
            {"event": "LOAD", "core": 0, "tx": 1, "addr": 0x1000, "value": 0},
            {"event": "BEGIN", "core": 1, "tx": 1},
            {"event": "STORE", "core": 1, "tx": 1, "addr": 0x1000, "value": 1},
            {"event": "COMMIT_START", "core": 1, "tx": 1},
            *phase_to_linearize(1, 1, 0x1000, 1),
            *phase_after_linearize(1, 1, 0x1000, 1),
            {"event": "ABORT", "core": 0, "tx": 1, "reason": "RAW"},
            {"event": "BEGIN", "core": 0, "tx": 2},
            {"event": "LOAD", "core": 0, "tx": 2, "addr": 0x1000, "value": 1},
            {"event": "COMMIT_START", "core": 0, "tx": 2},
            {"event": "COMMIT_LINEARIZE", "core": 0, "tx": 2, "order": 2},
            {"event": "COMMIT_END", "core": 0, "tx": 2},
        ]
        for event in events:
            c.consume(event)
        c.finish()
        self.assertEqual(c.memory[0x1000], 1)

    def test_dirty_read_is_rejected(self):
        c = Checker({0x1000: 0})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume(
            {"event": "STORE", "core": 0, "tx": 1, "addr": 0x1000, "value": 9}
        )
        c.consume({"event": "BEGIN", "core": 1, "tx": 1})
        with self.assertRaises(TraceError):
            c.consume(
                {"event": "LOAD", "core": 1, "tx": 1,
                 "addr": 0x1000, "value": 9}
            )

    def test_stale_commit_is_rejected(self):
        c = Checker({0x1000: 0})
        events = [
            {"event": "BEGIN", "core": 0, "tx": 1},
            {"event": "LOAD", "core": 0, "tx": 1, "addr": 0x1000, "value": 0},
            {"event": "BEGIN", "core": 1, "tx": 1},
            {"event": "STORE", "core": 1, "tx": 1, "addr": 0x1000, "value": 1},
            {"event": "COMMIT_START", "core": 1, "tx": 1},
            *phase_to_linearize(1, 1, 0x1000, 1),
            *phase_after_linearize(1, 1, 0x1000, 1),
            {"event": "COMMIT_START", "core": 0, "tx": 1},
        ]
        for event in events:
            c.consume(event)
        with self.assertRaises(TraceError):
            c.consume({
                "event": "COMMIT_LINEARIZE", "core": 0, "tx": 1,
                "order": 2,
            })

    def test_untracked_private_memory_is_ignored(self):
        c = Checker({0x1000: 0}, tracked_ranges=[(0x1000, 0x1100)])
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume({"event": "LOAD", "core": 0, "tx": 1,
                   "addr": 0x2000, "value": 99})
        c.consume({"event": "COMMIT_START", "core": 0, "tx": 1})
        c.consume({
            "event": "COMMIT_LINEARIZE", "core": 0, "tx": 1, "order": 1
        })
        c.consume({"event": "COMMIT_END", "core": 0, "tx": 1})
        c.finish()

    def test_commit_without_start_is_rejected(self):
        c = Checker({})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        with self.assertRaises(TraceError):
            c.consume({"event": "COMMIT_END", "core": 0, "tx": 1})

    def test_load_after_linearization_precedes_commit_end(self):
        c = Checker({0x1000: 0})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume({
            "event": "STORE", "core": 0, "tx": 1,
            "addr": 0x1000, "value": 1,
        })
        c.consume({"event": "COMMIT_START", "core": 0, "tx": 1})
        for event in phase_to_linearize(0, 1, 0x1000, 1):
            c.consume(event)
        c.consume({"event": "BEGIN", "core": 1, "tx": 1})
        c.consume({
            "event": "LOAD", "core": 1, "tx": 1,
            "addr": 0x1000, "value": 1,
        })
        for event in phase_after_linearize(0, 1, 0x1000, 1):
            c.consume(event)
        c.consume({"event": "COMMIT_START", "core": 1, "tx": 1})
        c.consume({
            "event": "COMMIT_LINEARIZE", "core": 1, "tx": 1, "order": 2
        })
        c.consume({"event": "COMMIT_END", "core": 1, "tx": 1})
        c.finish()

    def test_abort_after_linearization_is_rejected(self):
        c = Checker({})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume({"event": "COMMIT_START", "core": 0, "tx": 1})
        c.consume({
            "event": "COMMIT_LINEARIZE", "core": 0, "tx": 1, "order": 1
        })
        with self.assertRaises(TraceError):
            c.consume({
                "event": "ABORT", "core": 0, "tx": 1, "reason": "late"
            })

    def test_nonmonotonic_commit_order_is_rejected(self):
        c = Checker({})
        for core, order in ((0, 2), (1, 1)):
            c.consume({"event": "BEGIN", "core": core, "tx": 1})
            c.consume({"event": "COMMIT_START", "core": core, "tx": 1})
            if core == 0:
                c.consume({
                    "event": "COMMIT_LINEARIZE", "core": core, "tx": 1,
                    "order": order,
                })
                c.consume({"event": "COMMIT_END", "core": core, "tx": 1})
            else:
                with self.assertRaises(TraceError):
                    c.consume({
                        "event": "COMMIT_LINEARIZE", "core": core, "tx": 1,
                        "order": order,
                    })

    def test_two_line_phase_orders_are_accepted(self):
        c = Checker({0x1000: 0, 0x2000: 0})
        for event in (
            {"event": "BEGIN", "core": 0, "tx": 1},
            {"event": "STORE", "core": 0, "tx": 1,
             "addr": 0x1000, "value": 1},
            {"event": "STORE", "core": 0, "tx": 1,
             "addr": 0x2000, "value": 1},
            {"event": "COMMIT_START", "core": 0, "tx": 1},
            {"event": "COMMIT_COLLECT", "core": 0, "tx": 1,
             "order": 1, "line": 0x2000},
            {"event": "COMMIT_COLLECT", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_COLLECT_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_COLLECT_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x2000},
            {"event": "COMMIT_PUBLISH", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000, "recipients": 1},
            {"event": "COMMIT_PUBLISH", "core": 0, "tx": 1,
             "order": 1, "line": 0x2000, "recipients": 0},
            {"event": "COMMIT_INSTALL_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x2000},
            {"event": "COMMIT_PUBLISH_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_INSTALL_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_LINEARIZE", "core": 0, "tx": 1,
             "order": 1},
            {"event": "COMMIT_RELEASE", "core": 0, "tx": 1,
             "order": 1, "line": 0x2000},
            {"event": "COMMIT_RELEASE", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_RELEASE_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_RELEASE_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x2000},
            {"event": "COMMIT_END", "core": 0, "tx": 1},
        ):
            c.consume(event)
        c.finish()

    def test_publish_before_collect_ack_is_rejected(self):
        c = Checker({})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume({"event": "COMMIT_START", "core": 0, "tx": 1})
        c.consume({"event": "COMMIT_COLLECT", "core": 0, "tx": 1,
                   "order": 1, "line": 0x1000})
        with self.assertRaises(TraceError):
            c.consume({"event": "COMMIT_PUBLISH", "core": 0, "tx": 1,
                       "order": 1, "line": 0x1000, "recipients": 0})

    def test_linearize_before_install_ack_is_rejected(self):
        c = Checker({})
        for event in (
            {"event": "BEGIN", "core": 0, "tx": 1},
            {"event": "COMMIT_START", "core": 0, "tx": 1},
            {"event": "COMMIT_COLLECT", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_COLLECT_ACK", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000},
            {"event": "COMMIT_PUBLISH", "core": 0, "tx": 1,
             "order": 1, "line": 0x1000, "recipients": 0},
        ):
            c.consume(event)
        with self.assertRaises(TraceError):
            c.consume({"event": "COMMIT_LINEARIZE", "core": 0, "tx": 1,
                       "order": 1})

    def test_commit_end_before_release_ack_is_rejected(self):
        c = Checker({})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume({"event": "COMMIT_START", "core": 0, "tx": 1})
        c.consume({"event": "COMMIT_LINEARIZE", "core": 0, "tx": 1,
                   "order": 1})
        # A read-only transaction has no release lines and is legal here.
        c.consume({"event": "COMMIT_END", "core": 0, "tx": 1})

        c = Checker({0x1000: 0})
        c.consume({"event": "BEGIN", "core": 0, "tx": 1})
        c.consume({"event": "STORE", "core": 0, "tx": 1,
                   "addr": 0x1000, "value": 1})
        c.consume({"event": "COMMIT_START", "core": 0, "tx": 1})
        for event in phase_to_linearize(0, 1, 0x1000, 1):
            c.consume(event)
        c.consume({"event": "COMMIT_RELEASE", "core": 0, "tx": 1,
                   "order": 1, "line": 0x1000})
        with self.assertRaises(TraceError):
            c.consume({"event": "COMMIT_END", "core": 0, "tx": 1})


if __name__ == "__main__":
    unittest.main()

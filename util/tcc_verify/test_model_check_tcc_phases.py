#!/usr/bin/env python3

import contextlib
import io
import unittest

from model_check_tcc_phases import (
    LOAD,
    WAIT,
    ModelError,
    State,
    Tx,
    check,
    check_invariants,
    classify_publish_tail,
    fifo_cycle_can_grant,
    fifo_enqueue_cycle,
    fifo_release_to_grant_cycles,
    timestamp_can_commit,
)


class PhaseModelTest(unittest.TestCase):
    def test_all_arbiters_exhaustively_complete(self):
        with contextlib.redirect_stdout(io.StringIO()):
            for mode in ("basic", "fifo", "timestamp"):
                states, edges, terminal = check(mode)
                self.assertGreater(states, 0)
                self.assertGreater(edges, states)
                self.assertGreater(terminal, 0)

    def test_readable_partial_publication_is_rejected(self):
        state = State(
            installed=(1, 0),
            committed=(0, 0),
            versions=(0, 0),
            busy=(-1, -1),
            owner=-1,
            fifo=(),
            next_age=0,
            order=0,
            txs=(Tx(), Tx()),
        )
        with self.assertRaises(ModelError):
            check_invariants(state, "basic")

    def test_older_active_timestamp_blocks_younger_waiter(self):
        state = State(
            installed=(0, 0),
            committed=(0, 0),
            versions=(0, 0),
            busy=(-1, -1),
            owner=-1,
            fifo=(),
            next_age=2,
            order=0,
            txs=(Tx(phase=LOAD, age=0), Tx(phase=WAIT, age=1)),
        )
        self.assertFalse(timestamp_can_commit(state, 1))

    def test_fifo_same_tick_tie_breaks_by_core_id(self):
        queue = fifo_enqueue_cycle((), 1, 10)
        queue = fifo_enqueue_cycle(queue, 0, 10)
        self.assertEqual(queue, ((10, 0), (10, 1)))

    def test_fifo_request_is_registered_before_grant(self):
        queue = fifo_enqueue_cycle((), 0, 10)
        self.assertFalse(fifo_cycle_can_grant(queue, 0, 10))
        self.assertTrue(fifo_cycle_can_grant(queue, 0, 11))

    def test_fifo_rejects_duplicate_outstanding_request(self):
        queue = fifo_enqueue_cycle((), 0, 10)
        with self.assertRaises(ModelError):
            fifo_enqueue_cycle(queue, 0, 11)

    def test_fifo_service_gap_measures_backlogged_release_to_grant(self):
        self.assertEqual(fifo_release_to_grant_cycles(20, 27, True), 7)

    def test_fifo_service_gap_excludes_empty_queue_idle_time(self):
        self.assertIsNone(fifo_release_to_grant_cycles(20, 200, False))

    def test_fifo_service_gap_rejects_grant_before_release(self):
        with self.assertRaises(ModelError):
            fifo_release_to_grant_cycles(20, 19, True)

    def test_publish_tail_classifies_both_paths_and_ties(self):
        self.assertEqual(classify_publish_tail(11, 7), "install")
        self.assertEqual(classify_publish_tail(7, 11), "l1")
        self.assertEqual(classify_publish_tail(11, 11), "tied")

    def test_publish_tail_rejects_negative_completion(self):
        with self.assertRaises(ModelError):
            classify_publish_tail(-1, 0)


if __name__ == "__main__":
    unittest.main()

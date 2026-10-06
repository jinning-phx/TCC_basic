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


if __name__ == "__main__":
    unittest.main()

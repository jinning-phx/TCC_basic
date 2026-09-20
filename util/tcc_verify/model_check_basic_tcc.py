#!/usr/bin/env python3
"""Bounded exhaustive checker for the abstract Basic-TCC commit contract."""

from collections import deque
from dataclasses import dataclass


@dataclass(frozen=True)
class Tx:
    pc: int = 0
    read_version: int = -1
    read_value: int = -1
    write_value: int = -1
    aborts: int = 0


@dataclass(frozen=True)
class State:
    memory: int
    version: int
    owner: int
    txs: tuple[Tx, Tx]


def replace_tx(state, core, tx, **state_changes):
    txs = list(state.txs)
    txs[core] = tx
    values = {
        "memory": state.memory,
        "version": state.version,
        "owner": state.owner,
        "txs": tuple(txs),
    }
    values.update(state_changes)
    return State(**values)


def successors(state):
    for core, tx in enumerate(state.txs):
        if tx.pc == 0:
            yield f"c{core}:begin", replace_tx(
                state, core, Tx(pc=1, aborts=tx.aborts)
            )
        elif tx.pc == 1:
            yield f"c{core}:load", replace_tx(
                state, core, Tx(
                    pc=2,
                    read_version=state.version,
                    read_value=state.memory,
                    aborts=tx.aborts,
                )
            )
        elif tx.pc == 2:
            yield f"c{core}:private_store", replace_tx(
                state, core, Tx(
                    pc=3,
                    read_version=tx.read_version,
                    read_value=tx.read_value,
                    write_value=tx.read_value + 1,
                    aborts=tx.aborts,
                )
            )
        elif tx.pc == 3 and state.owner == -1:
            yield f"c{core}:token", replace_tx(
                state, core, Tx(
                    pc=4,
                    read_version=tx.read_version,
                    read_value=tx.read_value,
                    write_value=tx.write_value,
                    aborts=tx.aborts,
                ), owner=core
            )
        elif tx.pc == 4 and state.owner == core:
            if tx.read_version != state.version:
                yield f"c{core}:abort", replace_tx(
                    state, core, Tx(pc=1, aborts=tx.aborts + 1), owner=-1
                )
            else:
                yield f"c{core}:commit", replace_tx(
                    state, core, Tx(
                        pc=5,
                        read_version=tx.read_version,
                        read_value=tx.read_value,
                        write_value=tx.write_value,
                        aborts=tx.aborts,
                    ),
                    memory=tx.write_value,
                    version=state.version + 1,
                    owner=-1,
                )


def check():
    initial = State(0, 0, -1, (Tx(), Tx()))
    queue = deque([initial])
    seen = {initial}
    edges = 0
    terminal = 0
    max_aborts = 0

    while queue:
        state = queue.popleft()
        assert state.owner in (-1, 0, 1)
        if state.owner != -1:
            assert state.txs[state.owner].pc == 4

        # Private stores must never modify committed memory.
        committed = sum(1 for tx in state.txs if tx.pc == 5)
        assert state.version == committed
        assert 0 <= state.memory <= committed

        next_states = list(successors(state))
        if not next_states:
            terminal += 1
            assert all(tx.pc == 5 for tx in state.txs)
            assert state.memory == 2
            assert state.version == 2

        for _, nxt in next_states:
            edges += 1
            max_aborts = max(max_aborts, *(tx.aborts for tx in nxt.txs))
            if nxt not in seen:
                seen.add(nxt)
                queue.append(nxt)

    print(
        f"PASS: states={len(seen)} transitions={edges} "
        f"terminal={terminal} max_aborts={max_aborts}"
    )


if __name__ == "__main__":
    check()

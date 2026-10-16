#!/usr/bin/env python3
"""Bounded exhaustive checker for a two-line phased TCC publication.

The model deliberately separates installed data from architecturally committed
data.  Both written lines become busy during collect, are installed one at a
time during publish, become one abstract transaction at LINEARIZE, and are then
released one at a time.  Loads cannot consume a busy line.  A transaction may
therefore temporarily read an old line before a remote commit and a new line
after release, but version validation must prevent that mixed snapshot from
committing.

This is a finite refinement model, not a proof of the C++/SLICC source.  It
explores two cores, two addresses, one transaction per core, and at most one RAW
abort/retry per transaction under Basic, FIFO, and oldest-timestamp scheduling.
"""

from __future__ import annotations

import argparse
from collections import deque
from dataclasses import dataclass, replace


IDLE = 0
LOAD = 1
PRIVATE_STORE = 2
REQUEST = 3
WAIT = 4
VALIDATE = 5
COLLECT = 6
PUBLISH = 7
LINEARIZE = 8
RELEASE = 9
END = 10
DONE = 11

PHASE_NAMES = {
    IDLE: "idle",
    LOAD: "load",
    PRIVATE_STORE: "store",
    REQUEST: "request",
    WAIT: "wait",
    VALIDATE: "validate",
    COLLECT: "collect",
    PUBLISH: "publish",
    LINEARIZE: "linearize",
    RELEASE: "release",
    END: "end",
    DONE: "done",
}

MODES = ("basic", "fifo", "timestamp")
MAX_ABORTS = 1


class ModelError(RuntimeError):
    pass


@dataclass(frozen=True)
class Tx:
    phase: int = IDLE
    read_mask: int = 0
    read_versions: tuple[int, int] = (-1, -1)
    read_values: tuple[int, int] = (-1, -1)
    write_values: tuple[int, int] = (-1, -1)
    age: int = -1
    aborts: int = 0
    commit_order: int = 0
    collected: int = 0
    published: int = 0
    released: int = 0


@dataclass(frozen=True)
class State:
    installed: tuple[int, int]
    committed: tuple[int, int]
    versions: tuple[int, int]
    busy: tuple[int, int]
    owner: int
    fifo: tuple[int, ...]
    next_age: int
    order: int
    txs: tuple[Tx, Tx]


def update_tuple(values, index, value):
    changed = list(values)
    changed[index] = value
    return tuple(changed)


def update_tx(state, core, tx, **changes):
    txs = update_tuple(state.txs, core, tx)
    return replace(state, txs=txs, **changes)


def active(tx):
    return tx.phase not in (IDLE, DONE)


def fifo_enqueue_cycle(queue, core, tick):
    """Sample one FIFO request using the RTL-facing (tick, core) key."""
    if any(waiter_core == core for _, waiter_core in queue):
        raise ModelError(f"c{core} enqueued twice")
    return tuple(sorted(queue + ((tick, core),)))


def fifo_cycle_can_grant(queue, core, tick):
    """A request sampled in cycle t cannot be granted before cycle t+1."""
    return bool(queue) and queue[0][1] == core and tick > queue[0][0]


def fifo_release_to_grant_cycles(release_cycle, grant_cycle, backlogged):
    """Return P only when a release leaves at least one FIFO waiter.

    Empty-queue application time is deliberately outside the arbitration
    service-gap term.  A grant cannot precede the release that enabled it.
    """
    if not backlogged:
        return None
    if grant_cycle < release_cycle:
        raise ModelError("FIFO grant precedes its enabling token release")
    return grant_cycle - release_cycle


def classify_publish_tail(install_completion, l1_completion):
    """Identify which concurrent acknowledgement path ends publish."""
    if install_completion < 0 or l1_completion < 0:
        raise ModelError("publish completion cycles must be non-negative")
    if install_completion > l1_completion:
        return "install"
    if l1_completion > install_completion:
        return "l1"
    return "tied"


def timestamp_can_commit(state, core):
    requester = state.txs[core]
    for other_core, other in enumerate(state.txs):
        if other_core == core or not active(other):
            continue
        if (other.age, other_core) < (requester.age, core):
            return False
    return True


def can_grant(state, core, mode):
    if state.owner != -1:
        return False
    if mode == "basic":
        return True
    if mode == "fifo":
        return bool(state.fifo) and state.fifo[0] == core
    if mode == "timestamp":
        return timestamp_can_commit(state, core)
    raise ValueError(mode)


def successors(state, mode):
    for core, tx in enumerate(state.txs):
        if tx.phase == IDLE:
            yield f"c{core}:begin(age={state.next_age})", update_tx(
                state,
                core,
                Tx(phase=LOAD, age=state.next_age, aborts=tx.aborts),
                next_age=state.next_age + 1,
            )

        elif tx.phase == LOAD:
            for line in (0, 1):
                bit = 1 << line
                if tx.read_mask & bit or state.busy[line] != -1:
                    continue
                read_mask = tx.read_mask | bit
                yield f"c{core}:load{line}={state.installed[line]}", update_tx(
                    state,
                    core,
                    replace(
                        tx,
                        phase=(
                            PRIVATE_STORE if read_mask == 0b11 else LOAD
                        ),
                        read_mask=read_mask,
                        read_versions=update_tuple(
                            tx.read_versions, line, state.versions[line]
                        ),
                        read_values=update_tuple(
                            tx.read_values, line, state.installed[line]
                        ),
                    ),
                )

        elif tx.phase == PRIVATE_STORE:
            writes = (tx.read_values[0] + 1, tx.read_values[1] + 1)
            yield f"c{core}:private_store={writes}", update_tx(
                state, core, replace(tx, phase=REQUEST, write_values=writes)
            )

        elif tx.phase == REQUEST:
            fifo = state.fifo
            if mode == "fifo":
                if core in fifo:
                    raise ModelError(f"c{core} enqueued twice")
                fifo += (core,)
            yield f"c{core}:request", update_tx(
                state, core, replace(tx, phase=WAIT), fifo=fifo
            )

        elif tx.phase == WAIT and can_grant(state, core, mode):
            fifo = state.fifo
            if mode == "fifo":
                fifo = fifo[1:]
            yield f"c{core}:grant", update_tx(
                state,
                core,
                replace(tx, phase=VALIDATE),
                owner=core,
                fifo=fifo,
            )

        elif tx.phase == VALIDATE and state.owner == core:
            stale = tx.read_versions != state.versions
            if stale:
                if tx.aborts >= MAX_ABORTS:
                    raise ModelError(f"c{core} requires more than one retry")
                # Conflict retry retains its original age, matching the current
                # single-age timestamp policy.
                yield f"c{core}:abort_retry", update_tx(
                    state,
                    core,
                    Tx(
                        phase=LOAD,
                        age=tx.age,
                        aborts=tx.aborts + 1,
                    ),
                    owner=-1,
                )
            else:
                if tx.read_values[0] != tx.read_values[1]:
                    raise ModelError(
                        f"c{core} validated a mixed snapshot {tx.read_values}"
                    )
                yield f"c{core}:validate", update_tx(
                    state, core, replace(tx, phase=COLLECT)
                )

        elif tx.phase == COLLECT and state.owner == core:
            for line in (0, 1):
                bit = 1 << line
                if tx.collected & bit:
                    continue
                if state.busy[line] != -1:
                    raise ModelError(f"collect found line {line} already busy")
                collected = tx.collected | bit
                yield f"c{core}:collect{line}", update_tx(
                    state,
                    core,
                    replace(
                        tx,
                        phase=PUBLISH if collected == 0b11 else COLLECT,
                        collected=collected,
                    ),
                    busy=update_tuple(state.busy, line, core),
                )

        elif tx.phase == PUBLISH and state.owner == core:
            for line in (0, 1):
                bit = 1 << line
                if tx.published & bit:
                    continue
                if state.busy[line] != core:
                    raise ModelError(f"publish lacks ownership of line {line}")
                published = tx.published | bit
                yield f"c{core}:publish{line}", update_tx(
                    state,
                    core,
                    replace(
                        tx,
                        phase=LINEARIZE if published == 0b11 else PUBLISH,
                        published=published,
                    ),
                    installed=update_tuple(
                        state.installed, line, tx.write_values[line]
                    ),
                )

        elif tx.phase == LINEARIZE and state.owner == core:
            if state.busy != (core, core):
                raise ModelError("linearize before both lines are busy")
            if state.installed != tx.write_values:
                raise ModelError("linearize before both lines are installed")
            order = state.order + 1
            yield f"c{core}:linearize(order={order})", update_tx(
                state,
                core,
                replace(tx, phase=RELEASE, commit_order=order),
                committed=state.installed,
                versions=(order, order),
                order=order,
            )

        elif tx.phase == RELEASE and state.owner == core:
            for line in (0, 1):
                bit = 1 << line
                if tx.released & bit:
                    continue
                if state.busy[line] != core:
                    raise ModelError(f"release lacks ownership of line {line}")
                released = tx.released | bit
                yield f"c{core}:release{line}", update_tx(
                    state,
                    core,
                    replace(
                        tx,
                        phase=END if released == 0b11 else RELEASE,
                        released=released,
                    ),
                    busy=update_tuple(state.busy, line, -1),
                )

        elif tx.phase == END and state.owner == core:
            if state.busy != (-1, -1):
                raise ModelError("commit ended before both lines were released")
            yield f"c{core}:commit_end", update_tx(
                state, core, replace(tx, phase=DONE), owner=-1
            )


def check_invariants(state, mode):
    if state.owner not in (-1, 0, 1):
        raise ModelError(f"invalid owner {state.owner}")

    busy_owners = {owner for owner in state.busy if owner != -1}
    if len(busy_owners) > 1:
        raise ModelError(f"two publishers own lines: {state.busy}")
    if busy_owners and busy_owners != {state.owner}:
        raise ModelError(
            f"busy lines {state.busy} do not match owner {state.owner}"
        )
    if state.owner == -1 and busy_owners:
        raise ModelError("busy line without a commit owner")

    if state.versions != (state.order, state.order):
        raise ModelError(
            f"line versions are not transaction-atomic: {state.versions}"
        )
    if state.committed != (state.order, state.order):
        raise ModelError(
            f"committed snapshot is not serial: {state.committed}"
        )

    # Any readable line must already agree with the atomic committed snapshot.
    for line in (0, 1):
        if state.busy[line] == -1:
            if state.installed[line] != state.committed[line]:
                raise ModelError(
                    f"readable line {line} exposes partial publication: "
                    f"installed={state.installed}, committed={state.committed}"
                )

    if mode == "fifo":
        if len(state.fifo) != len(set(state.fifo)):
            raise ModelError(f"duplicate FIFO entries {state.fifo}")
        for core in state.fifo:
            if state.txs[core].phase != WAIT:
                raise ModelError(f"FIFO contains non-waiter c{core}")
    elif state.fifo:
        raise ModelError(f"{mode} unexpectedly uses FIFO {state.fifo}")

    if state.owner != -1:
        owner_phase = state.txs[state.owner].phase
        if owner_phase < VALIDATE or owner_phase > END:
            raise ModelError(
                f"owner c{state.owner} has phase {PHASE_NAMES[owner_phase]}"
            )
        if state.owner in state.fifo:
            raise ModelError("owner remains in FIFO")

    for core, tx in enumerate(state.txs):
        if tx.aborts > MAX_ABORTS:
            raise ModelError(f"c{core} exceeded bounded abort count")
        if tx.phase == IDLE and tx.age != -1:
            raise ModelError(f"idle c{core} already has an age")
        if active(tx) and tx.age < 0:
            raise ModelError(f"active c{core} lacks an age")
        if tx.phase >= PRIVATE_STORE and tx.read_mask != 0b11:
            raise ModelError(f"c{core} left load before reading both lines")
        if tx.phase == DONE and tx.commit_order == 0:
            raise ModelError(f"done c{core} lacks a commit order")
        if tx.phase >= PUBLISH and tx.collected != 0b11:
            raise ModelError(f"c{core} left collect before both lines")
        if tx.phase >= LINEARIZE and tx.published != 0b11:
            raise ModelError(f"c{core} left publish before both lines")
        if tx.phase >= END and tx.released != 0b11:
            raise ModelError(f"c{core} ended before both releases")
        if RELEASE <= tx.phase <= END:
            if tx.commit_order == 0:
                raise ModelError(f"linearized c{core} lacks commit order")


def render_counterexample(state, parents, action, error):
    trace = [action]
    cursor = state
    while parents[cursor] is not None:
        cursor, previous_action = parents[cursor]
        trace.append(previous_action)
    trace.reverse()
    return "\n".join(
        [f"FAIL: {error}", "counterexample:"]
        + [f"  {index + 1:02d}. {step}" for index, step in enumerate(trace)]
    )


def check(mode):
    initial = State(
        installed=(0, 0),
        committed=(0, 0),
        versions=(0, 0),
        busy=(-1, -1),
        owner=-1,
        fifo=(),
        next_age=0,
        order=0,
        txs=(Tx(), Tx()),
    )
    queue = deque([initial])
    seen = {initial}
    parents = {initial: None}
    edges = 0
    terminal = 0
    max_depth = 0
    depths = {initial: 0}

    while queue:
        state = queue.popleft()
        check_invariants(state, mode)
        next_states = list(successors(state, mode))
        if not next_states:
            terminal += 1
            if not all(tx.phase == DONE for tx in state.txs):
                raise ModelError(
                    render_counterexample(
                        state, parents, "deadlock", "non-terminal deadlock"
                    )
                )
            if (
                state.installed != (2, 2)
                or state.committed != (2, 2)
                or state.versions != (2, 2)
                or state.order != 2
                or state.owner != -1
                or state.busy != (-1, -1)
                or state.fifo
            ):
                raise ModelError(
                    render_counterexample(
                        state,
                        parents,
                        "terminal",
                        f"invalid terminal state {state}",
                    )
                )

        for action, nxt in next_states:
            edges += 1
            try:
                check_invariants(nxt, mode)
            except ModelError as error:
                raise ModelError(
                    render_counterexample(state, parents, action, error)
                ) from error
            if nxt not in seen:
                seen.add(nxt)
                parents[nxt] = (state, action)
                depths[nxt] = depths[state] + 1
                max_depth = max(max_depth, depths[nxt])
                queue.append(nxt)

    max_aborts = max(tx.aborts for state in seen for tx in state.txs)
    print(
        f"PASS mode={mode} states={len(seen)} transitions={edges} "
        f"terminal={terminal} max_depth={max_depth} "
        f"max_aborts={max_aborts}"
    )
    return len(seen), edges, terminal


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--mode", choices=("all",) + MODES, default="all")
    args = parser.parse_args()
    modes = MODES if args.mode == "all" else (args.mode,)
    for mode in modes:
        check(mode)


if __name__ == "__main__":
    main()

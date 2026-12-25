#!/usr/bin/env python3
"""Bounded inductive check of the abstract TCC commit protocol.

State per node n: active, perm (commit permission), doomed, read[l] (version
read or -1), write[l], seq, phase, done. Global: version[l], pdone[p].

Transitions: begin / read / write / permission / commit / abort, where
  * read, write and permission require an active, not-doomed transaction;
  * commit is enabled only if no other active node holds commit permission
    and the ordered phase is the oldest pending one;
  * commit bumps the version of every written line and dooms every other
    active transaction that read such a line at the version it read;
  * abort is possible only for a doomed transaction.

The checked inductive invariants are:
  I-2  a node that holds commit permission is never doomed;
  I-3  an active, not-doomed reader's read set stays valid;
  I-4  ordered phases commit oldest-first.

The mechanism model is checked under Init ⇒ Inv and Inv ∧ T ⇒ Inv′.
A mutated model that removes the commit-token guard must produce an I-2
counterexample. The checked state space has two nodes, two cache lines and
at most two transactions per node. This is an abstraction of the protocol,
not a formal refinement proof for the C++/SLICC implementation; see
docs/tcc/TCC_CONFORMANCE_SPEC.md and docs/tcc/VALIDATION.md.
"""

from z3 import (
    And,
    Bool,
    If,
    Implies,
    Int,
    Not,
    Or,
    Solver,
    sat,
    unsat,
)

L, N, MAXT = 2, 2, 2


def st(prefix):
    return {
        "active": [Bool(f"{prefix}a{n}") for n in range(N)],
        "perm": [Bool(f"{prefix}p{n}") for n in range(N)],
        "doomed": [Bool(f"{prefix}d{n}") for n in range(N)],
        "read": [
            [Int(f"{prefix}r{n}_{line}") for line in range(L)]
            for n in range(N)
        ],
        "write": [
            [Bool(f"{prefix}w{n}_{line}") for line in range(L)]
            for n in range(N)
        ],
        "seq": [Int(f"{prefix}s{n}") for n in range(N)],
        "phase": [Int(f"{prefix}f{n}") for n in range(N)],
        "done": [Int(f"{prefix}c{n}") for n in range(N)],
        "version": [Int(f"{prefix}v{line}") for line in range(L)],
        "pdone": [Bool(f"{prefix}g{p}") for p in range(2)],
    }


def bounds(state):
    constraints = []
    for node in range(N):
        constraints += [
            state["seq"][node] >= 0,
            state["seq"][node] <= MAXT,
            state["done"][node] >= 0,
            state["done"][node] <= MAXT,
            state["phase"][node] >= -1,
            state["phase"][node] <= 1,
        ]
        constraints += [state["read"][node][line] >= -1 for line in range(L)]
    constraints += [state["version"][line] >= 0 for line in range(L)]
    constraints += [state["version"][line] <= 2 * MAXT for line in range(L)]
    return constraints


def init(state):
    constraints = []
    for node in range(N):
        constraints += [
            Not(state["active"][node]),
            Not(state["perm"][node]),
            Not(state["doomed"][node]),
            state["seq"][node] == 0,
            state["phase"][node] == -1,
            state["done"][node] == 0,
        ]
        constraints += [state["read"][node][line] == -1 for line in range(L)]
        constraints += [Not(state["write"][node][line]) for line in range(L)]
    constraints += [state["version"][line] == 0 for line in range(L)]
    constraints += [Not(state["pdone"][p]) for p in range(2)]
    return constraints


def same(before, after, skip):
    constraints = []
    for node in range(N):
        for field in ("active", "perm", "doomed", "seq", "phase", "done"):
            if (field, node) not in skip:
                constraints.append(before[field][node] == after[field][node])
        for line in range(L):
            if ("read", node, line) not in skip:
                constraints.append(
                    before["read"][node][line] == after["read"][node][line]
                )
            if ("write", node, line) not in skip:
                constraints.append(
                    before["write"][node][line] == after["write"][node][line]
                )
    for line in range(L):
        if ("version", line) not in skip:
            constraints.append(
                before["version"][line] == after["version"][line]
            )
    for phase in range(2):
        if ("pdone", phase) not in skip:
            constraints.append(before["pdone"][phase] == after["pdone"][phase])
    return constraints


def trans(before, after, mutated):
    transitions = []
    for node in range(N):
        # begin
        body = [
            Not(before["active"][node]),
            before["seq"][node] < MAXT,
            after["active"][node],
            Not(after["perm"][node]),
            Not(after["doomed"][node]),
            after["seq"][node] == before["seq"][node] + 1,
            after["phase"][node] == node,
            after["done"][node] == before["done"][node],
        ]
        body += [after["read"][node][line] == -1 for line in range(L)]
        body += [Not(after["write"][node][line]) for line in range(L)]
        body += same(
            before,
            after,
            {
                ("active", node),
                ("perm", node),
                ("doomed", node),
                ("seq", node),
                ("phase", node),
                ("done", node),
            }
            | {("read", node, line) for line in range(L)}
            | {("write", node, line) for line in range(L)},
        )
        transitions.append(And(body))

        live = [before["active"][node], Not(before["doomed"][node])]
        for line in range(L):
            # read
            body = live + [
                before["read"][node][line] == -1,
                after["read"][node][line] == before["version"][line],
            ]
            body += same(before, after, {("read", node, line)})
            transitions.append(And(body))

            # write
            body = live + [after["write"][node][line]]
            body += same(before, after, {("write", node, line)})
            transitions.append(And(body))

        # commit permission
        body = live + [
            Not(before["perm"][node]),
            after["perm"][node],
        ]
        body += same(before, after, {("perm", node)})
        transitions.append(And(body))

        # commit
        guard = [before["active"][node], Not(before["doomed"][node])]
        if not mutated:
            guard.append(
                And(
                    [
                        Or(
                            other == node,
                            Not(before["active"][other]),
                            Not(before["perm"][other]),
                        )
                        for other in range(N)
                    ]
                )
            )
        guard.append(
            Implies(
                before["phase"][node] == 1,
                before["pdone"][0],
            )
        )
        body = guard + [
            Not(after["active"][node]),
            after["phase"][node] == -1,
            after["done"][node] == before["done"][node] + 1,
            after["pdone"][0]
            == Or(
                before["pdone"][0],
                before["phase"][node] == 0,
            ),
            after["pdone"][1]
            == Or(
                before["pdone"][1],
                before["phase"][node] == 1,
            ),
        ]
        for line in range(L):
            body.append(
                after["version"][line]
                == If(
                    before["write"][node][line],
                    before["version"][line] + 1,
                    before["version"][line],
                )
            )
        for other in range(N):
            if other == node:
                body.append(Not(after["doomed"][other]))
                continue
            invalidated = Or(
                [
                    And(
                        before["write"][node][line],
                        before["read"][other][line] == before["version"][line],
                    )
                    for line in range(L)
                ]
            )
            body.append(
                after["doomed"][other]
                == Or(before["doomed"][other], invalidated)
            )
        body += same(
            before,
            after,
            {
                ("active", node),
                ("phase", node),
                ("done", node),
            }
            | {("version", line) for line in range(L)}
            | {("doomed", other) for other in range(N)}
            | {("pdone", 0), ("pdone", 1)},
        )
        transitions.append(And(body))

        # abort a doomed transaction
        body = [
            before["active"][node],
            before["doomed"][node],
            Not(after["active"][node]),
            Not(after["doomed"][node]),
        ]
        body += same(
            before,
            after,
            {("active", node), ("doomed", node)},
        )
        transitions.append(And(body))
    return Or(transitions)


def invariant_i2(state):
    return And(
        [
            Implies(
                And(state["active"][node], state["perm"][node]),
                Not(state["doomed"][node]),
            )
            for node in range(N)
        ]
    )


def invariant_i3(state):
    return And(
        [
            Implies(
                And(
                    state["active"][node],
                    Not(state["doomed"][node]),
                    state["read"][node][line] >= 0,
                ),
                state["version"][line] == state["read"][node][line],
            )
            for node in range(N)
            for line in range(L)
        ]
    )


def invariant_i4(state):
    return Implies(state["pdone"][1], state["pdone"][0])


INVARIANTS = (
    ("I-2", invariant_i2),
    ("I-3", invariant_i3),
    ("I-4", invariant_i4),
)


def prove(label, mutated):
    before = st("a_")
    after = st("b_")
    results = {}

    for name, invariant in INVARIANTS:
        initial = Solver()
        initial.add(bounds(before))
        initial.add(init(before))
        initial.add(Not(invariant(before)))
        initial_result = initial.check()

        step = Solver()
        step.add(bounds(before))
        step.add(bounds(after))
        step.add(invariant(before))
        step.add(trans(before, after, mutated))
        step.add(Not(invariant(after)))
        step_result = step.check()

        results[name] = (initial_result, step_result)
        print(
            f"[{label}] {name}: "
            f"init -> {initial_result}, step -> {step_result}"
        )
        if step_result == sat:
            model = step.model()
            for node in range(N):
                print(
                    f"      a node{node}: "
                    f"active={model.eval(before['active'][node])} "
                    f"perm={model.eval(before['perm'][node])} "
                    f"doomed={model.eval(before['doomed'][node])} "
                    f"read={[model.eval(before['read'][node][line]) for line in range(L)]} "
                    f"write={[model.eval(before['write'][node][line]) for line in range(L)]}"
                )
            print(
                "      a version="
                f"{[model.eval(before['version'][line]) for line in range(L)]}"
            )
    return results


def main():
    print(f"model: nodes={N} lines={L} max_txns_per_node={MAXT}")
    mechanism = prove("mechanism model", mutated=False)
    mutated = prove("mutated: commit ignores the token", mutated=True)

    mechanism_ok = all(
        initial_result == unsat and step_result == unsat
        for initial_result, step_result in mechanism.values()
    )
    mutation_ok = mutated["I-2"][0] == unsat and mutated["I-2"][1] == sat

    print(
        "summary: "
        f"mechanism={'PASS' if mechanism_ok else 'FAIL'}, "
        f"mutation_negative_control={'PASS' if mutation_ok else 'FAIL'}"
    )
    return 0 if mechanism_ok and mutation_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

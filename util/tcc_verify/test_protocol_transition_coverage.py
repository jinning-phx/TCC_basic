#!/usr/bin/env python3
import tempfile
import unittest
from pathlib import Path

from protocol_transition_coverage import (
    declared_transitions,
    load_classifications,
    observed_transitions,
)


ROOT = Path(__file__).resolve().parents[2]
L1 = ROOT / "src/mem/ruby/protocol/TCC-cache.sm"
DIRECTORY = ROOT / "src/mem/ruby/protocol/TCC-dir.sm"
CLASSIFICATION = Path(__file__).with_name(
    "protocol_transition_classification.json"
)


class ProtocolTransitionCoverageTest(unittest.TestCase):
    def test_every_declared_transition_is_classified_exactly_once(self):
        declared = {
            "L1Cache": declared_transitions(L1),
            "Directory": declared_transitions(DIRECTORY),
        }
        classified = load_classifications(CLASSIFICATION)
        self.assertEqual(set(declared), set(classified))
        for machine in declared:
            self.assertEqual(
                declared[machine],
                set(classified[machine]),
                f"stale transition classification for {machine}",
            )

    def test_protocol_trace_parser_keeps_phase_transitions(self):
        trace = "\n".join([
            " 10 0 Directory CommitData I>C 0x1000",
            " 20 0 Directory Publish C>P 0x1000",
            " 30 0 L1Cache CommitDataAck V>V 0x1000",
            " 40 0 L1Cache CommitReleaseAck I>I 0x1000",
        ])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "protocol.log"
            path.write_text(trace + "\n")
            observed = observed_transitions([path])
        self.assertEqual(
            observed["Directory"],
            {("I", "CommitData", "C"), ("C", "Publish", "P")},
        )
        self.assertEqual(
            observed["L1Cache"],
            {
                ("V", "CommitDataAck", "V"),
                ("I", "CommitReleaseAck", "I"),
            },
        )


if __name__ == "__main__":
    unittest.main()

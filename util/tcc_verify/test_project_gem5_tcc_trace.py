#!/usr/bin/env python3
import unittest

from project_gem5_tcc_trace import (
    ProjectionError,
    project,
    verify_stats,
)


def record(tick, core, payload):
    return (
        f" {tick}: system.ruby.l1_cntrl{core}.sequencer: "
        f"TCC_TRACE {payload}\n"
    )


class ProjectTraceTest(unittest.TestCase):
    def test_projection_and_range_filter(self):
        lines = [
            "unrelated debug output\n",
            record(10, 0, '{"event":"BEGIN","core":0,"tx":1}'),
            record(
                11,
                0,
                '{"event":"LOAD","core":0,"tx":1,' '"addr":4096,"value":7}',
            ),
            record(
                12,
                0,
                '{"event":"STORE","core":0,"tx":1,' '"addr":8192,"value":9}',
            ),
            record(13, 0, '{"event":"COMMIT_START","core":0,"tx":1}'),
            record(
                14,
                0,
                '{"event":"COMMIT_LINEARIZE","core":0,"tx":1,' '"order":1}',
            ),
            record(15, 0, '{"event":"COMMIT_END","core":0,"tx":1}'),
        ]
        events, summary = project(lines, [(0x1000, 0x1100)])
        self.assertEqual(
            [event["event"] for event in events],
            [
                "BEGIN",
                "LOAD",
                "COMMIT_START",
                "COMMIT_LINEARIZE",
                "COMMIT_END",
            ],
        )
        self.assertEqual(summary["concrete_events"], 6)
        self.assertEqual(summary["projected_events"], 5)
        self.assertEqual(summary["dropped_data_events"], 1)
        self.assertEqual(summary["cores"], [0])

    def test_component_core_mismatch_is_rejected(self):
        with self.assertRaises(ProjectionError):
            project([record(10, 1, '{"event":"BEGIN","core":0,"tx":1}')])

    def test_decreasing_tick_is_rejected(self):
        with self.assertRaises(ProjectionError):
            project(
                [
                    record(11, 0, '{"event":"BEGIN","core":0,"tx":1}'),
                    record(10, 0, '{"event":"COMMIT_START","core":0,"tx":1}'),
                ]
            )

    def test_malformed_marker_is_rejected(self):
        with self.assertRaises(ProjectionError):
            project(["10: component: TCC_TRACE not-json\n"])

    def test_unknown_event_is_rejected(self):
        with self.assertRaises(ProjectionError):
            project([record(10, 0, '{"event":"PUBLISH","core":0,"tx":1}')])

    def test_known_diagnostic_event_is_ignored(self):
        events, summary = project(
            [
                record(10, 0, '{"event":"BEGIN","core":0,"tx":1}'),
                record(
                    11,
                    0,
                    '{"event":"PREP_READY","core":0,"tx":1,'
                    '"sequence":0,"lines":3,"bytes":216}',
                ),
                record(12, 0, '{"event":"COMMIT_START","core":0,"tx":1}'),
            ]
        )
        self.assertEqual(
            [event["event"] for event in events],
            ["BEGIN", "COMMIT_START"],
        )
        self.assertEqual(summary["ignored_diagnostic_events"], 1)
        self.assertEqual(summary["diagnostic_event_counts"], {"PREP_READY": 1})

    def test_abort_reason_is_preserved(self):
        events, summary = project(
            [
                record(10, 2, '{"event":"BEGIN","core":2,"tx":4}'),
                record(
                    11,
                    2,
                    '{"event":"ABORT","core":2,"tx":4,' '"reason":"conflict"}',
                ),
            ]
        )
        self.assertEqual(events[-1]["reason"], "conflict")
        self.assertEqual(summary["event_counts"]["ABORT"], 1)

    def test_phase_fields_are_projected(self):
        events, summary = project(
            [
                record(
                    10,
                    0,
                    '{"event":"COMMIT_PUBLISH","core":0,"tx":1,'
                    '"order":3,"line":4096,"recipients":2}',
                ),
                record(
                    11,
                    0,
                    '{"event":"COMMIT_PUBLISH_ACK","core":0,'
                    '"tx":1,"order":3,"line":4096}',
                ),
            ]
        )
        self.assertEqual(events[0]["line"], 4096)
        self.assertEqual(events[0]["recipients"], 2)
        self.assertEqual(summary["event_counts"]["COMMIT_PUBLISH_ACK"], 1)

    def test_nontransactional_store_has_no_transaction_id(self):
        events, summary = project(
            [
                record(
                    10,
                    1,
                    '{"event":"NON_TX_STORE","core":1,'
                    '"addr":4096,"paddr":8192,"value":23}',
                ),
            ]
        )
        self.assertEqual(
            events,
            [
                {
                    "event": "NON_TX_STORE",
                    "core": 1,
                    "addr": 4096,
                    "paddr": 8192,
                    "value": 23,
                }
            ],
        )
        self.assertEqual(summary["event_counts"]["NON_TX_STORE"], 1)

    def test_nontransactional_store_obeys_range_filter(self):
        events, summary = project(
            [
                record(
                    10,
                    1,
                    '{"event":"NON_TX_STORE","core":1,'
                    '"addr":8192,"value":23}',
                ),
            ],
            [(0x1000, 0x1100)],
        )
        self.assertEqual(events, [])
        self.assertEqual(summary["dropped_data_events"], 1)

    def test_stats_cross_check(self):
        summary = {
            "event_counts": {
                "BEGIN": 3,
                "COMMIT_LINEARIZE": 2,
                "COMMIT_END": 2,
                "ABORT": 1,
            }
        }
        verify_stats(
            [
                "system.x.m_tm_begins 3 # begin\n",
                "system.x.m_tm_commits 2 # commit\n",
                "system.x.m_tm_aborts 1 # abort\n",
            ],
            summary,
        )
        self.assertTrue(summary["stats_verified"])
        with self.assertRaises(ProjectionError):
            verify_stats(
                [
                    "system.x.m_tm_begins 4\n",
                    "system.x.m_tm_commits 2\n",
                    "system.x.m_tm_aborts 1\n",
                ],
                summary,
            )

    def test_phase_stats_cross_check(self):
        summary = {
            "event_counts": {
                "BEGIN": 1,
                "COMMIT_COLLECT": 2,
                "COMMIT_COLLECT_ACK": 2,
                "COMMIT_PUBLISH": 2,
                "COMMIT_INSTALL_ACK": 2,
                "COMMIT_PUBLISH_ACK": 3,
                "COMMIT_LINEARIZE": 1,
                "COMMIT_RELEASE": 2,
                "COMMIT_RELEASE_ACK": 2,
                "COMMIT_END": 1,
            }
        }
        verify_stats(
            [
                "system.x.m_tm_begins 1\n",
                "system.x.m_tm_commits 1\n",
                "system.x.m_tm_aborts 0\n",
                "system.x.m_tcc_commit_data_messages 2\n",
                "system.x.m_tcc_commit_data_acks 2\n",
                "system.x.m_tcc_commit_install_acks 2\n",
                "system.x.m_tcc_commit_publish_acks 3\n",
                "system.x.m_tcc_commit_release_acks 2\n",
            ],
            summary,
        )
        self.assertTrue(summary["stats_verified"])

        summary["event_counts"]["COMMIT_RELEASE_ACK"] = 1
        with self.assertRaises(ProjectionError):
            verify_stats(
                [
                    "system.x.m_tm_begins 1\n",
                    "system.x.m_tm_commits 1\n",
                    "system.x.m_tm_aborts 0\n",
                    "system.x.m_tcc_commit_data_messages 2\n",
                    "system.x.m_tcc_commit_data_acks 2\n",
                    "system.x.m_tcc_commit_install_acks 2\n",
                    "system.x.m_tcc_commit_publish_acks 3\n",
                    "system.x.m_tcc_commit_release_acks 2\n",
                ],
                summary,
            )


if __name__ == "__main__":
    unittest.main()

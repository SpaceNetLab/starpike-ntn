from __future__ import annotations

import unittest

from ueran_topology.model import TopologyError, build_topology
from ueran_topology.patterns import balanced_counts, expand_counts, hotspot_counts


class TopologyModelTests(unittest.TestCase):
    def test_one_cell_two_ues_get_unique_identity_and_ip(self) -> None:
        topology = build_topology(
            {
                "name": "shared",
                "cells": [{"id": 1}],
                "ues": [
                    {"id": 1, "serving_cell": 1},
                    {"id": 2, "serving_cell": 1},
                ],
            }
        )
        self.assertEqual(len(topology.cells), 1)
        self.assertEqual(len(topology.ues), 2)
        self.assertEqual({ue.serving_cell for ue in topology.ues}, {1})
        self.assertEqual(len({ue.imsi for ue in topology.ues}), 2)
        self.assertEqual(len({ue.ip for ue in topology.ues}), 2)
        self.assertTrue(all(len(ue.imsi) == 15 for ue in topology.ues))

    def test_unknown_serving_cell_is_rejected(self) -> None:
        with self.assertRaisesRegex(TopologyError, "unknown cells"):
            build_topology(
                {
                    "cells": [{"id": 1}],
                    "ues": [{"id": 1, "serving_cell": 2}],
                }
            )

    def test_duplicate_imsi_is_rejected(self) -> None:
        with self.assertRaisesRegex(TopologyError, "duplicate IMSI"):
            build_topology(
                {
                    "cells": [{"id": 1}],
                    "ues": [
                        {"id": 1, "serving_cell": 1, "imsi": "001019000000001"},
                        {"id": 2, "serving_cell": 1, "imsi": "001019000000001"},
                    ],
                }
            )

    def test_serving_cell_must_be_a_candidate(self) -> None:
        with self.assertRaisesRegex(TopologyError, "serving cell must be present"):
            build_topology(
                {
                    "cells": [{"id": 1}, {"id": 2}],
                    "ues": [{"id": 1, "serving_cell": 1, "candidate_cells": [2]}],
                }
            )

    def test_balanced_and_hotspot_counts_are_exact(self) -> None:
        cells = range(1, 11)
        self.assertEqual(set(balanced_counts(760, cells).values()), {76})
        hotspot = hotspot_counts(760, cells, (1, 2))
        self.assertEqual(hotspot[1], 304)
        self.assertEqual(hotspot[2], 304)
        self.assertEqual({hotspot[index] for index in range(3, 11)}, {19})
        self.assertEqual(len(expand_counts(hotspot)), 760)

    def test_non_integral_hotspot_split_is_rejected(self) -> None:
        with self.assertRaises(TopologyError):
            hotspot_counts(42, range(1, 11), (1, 2))

    def test_mobility_requires_source_serving_and_both_candidates(self) -> None:
        topology = build_topology(
            {
                "cells": [{"id": 1}, {"id": 2}],
                "ues": [
                    {
                        "id": 1,
                        "serving_cell": 1,
                        "candidate_cells": [1, 2],
                        "mobility": {"source_cell": 1, "target_cell": 2, "trigger_offset_ms": 500},
                    }
                ],
            }
        )
        self.assertEqual(topology.ues[0].mobility.source_cell, 1)
        self.assertEqual(topology.ues[0].mobility.target_cell, 2)
        self.assertEqual(topology.ues[0].mobility.trigger_offset_ms, 500)

        with self.assertRaisesRegex(TopologyError, "mobility cells must be present"):
            build_topology(
                {
                    "cells": [{"id": 1}, {"id": 2}],
                    "ues": [
                        {
                            "id": 1,
                            "serving_cell": 1,
                            "candidate_cells": [1],
                            "mobility": {"source_cell": 1, "target_cell": 2},
                        }
                    ],
                }
            )


if __name__ == "__main__":
    unittest.main()

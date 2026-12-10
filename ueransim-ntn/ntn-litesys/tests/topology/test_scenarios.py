from __future__ import annotations

import unittest
from pathlib import Path

from ueran_cli.scenario import load_scenario
from ueran_topology.scenario import load_scenario as load_topology_scenario


ROOT = Path(__file__).resolve().parents[2]


class ScenarioPathTests(unittest.TestCase):
    def test_pair_scenarios_resolve_repository_trace(self) -> None:
        scenarios = ROOT / "docker" / "scenarios"
        paths = sorted(scenarios.glob("*.yaml"))
        self.assertTrue(paths)
        for path in paths:
            with self.subTest(path=path.name):
                loaded = load_scenario(path)
                self.assertTrue(Path(loaded["trace_host_path"]).is_file())

    def test_topology_scenarios_resolve_repository_trace(self) -> None:
        scenarios = ROOT / "docker" / "topology" / "scenarios"
        paths = sorted(scenarios.glob("*.yaml"))
        self.assertTrue(paths)
        for path in paths:
            with self.subTest(path=path.name):
                loaded = load_topology_scenario(path)
                self.assertTrue(loaded.trace_host_path.is_file())


if __name__ == "__main__":
    unittest.main()

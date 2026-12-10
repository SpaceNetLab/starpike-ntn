from __future__ import annotations

import hashlib
import json
import tempfile
import unittest
from pathlib import Path

import yaml

from ueran_cli.compose import render_compose
from ueran_cli.pairs import pair
from ueran_topology.render import render_bundle
from ueran_topology.scenario import load_scenario


ROOT = Path(__file__).resolve().parents[2]
SCENARIOS = ROOT / "docker" / "topology" / "scenarios"


class TopologyRenderTests(unittest.TestCase):
    def test_shared_1x2_renders_three_services_and_one_gnb_ip(self) -> None:
        scenario = load_scenario(SCENARIOS / "shared-1x2.yaml")
        with tempfile.TemporaryDirectory() as directory:
            bundle = render_bundle(scenario, Path(directory) / "bundle", start_unix_ms=1234567890000)
            compose = yaml.safe_load(bundle.compose_file.read_text())
            self.assertEqual(len(compose["services"]), 3)
            self.assertEqual(len(bundle.gnb_services), 1)
            self.assertEqual(len(bundle.ue_services), 2)
            gnb_ip = scenario.topology.cells[0].ip
            for ue in scenario.topology.ues:
                config = yaml.safe_load((bundle.root / "configs" / f"{ue.name}.yaml").read_text())
                self.assertEqual(config["gnbSearchList"], [gnb_ip])
                self.assertEqual(config["ntn"]["trace"]["startUnixMs"], 1234567890000)
            manifest = json.loads(bundle.manifest_file.read_text())
            self.assertEqual(manifest["cell_count"], 1)
            self.assertEqual(manifest["ue_count"], 2)
            self.assertEqual(manifest["node_count"], 3)

    def test_render_is_append_only(self) -> None:
        scenario = load_scenario(SCENARIOS / "shared-1x1.yaml")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "bundle"
            render_bundle(scenario, root, start_unix_ms=1234567890000)
            with self.assertRaisesRegex(ValueError, "refusing to overwrite"):
                render_bundle(scenario, root, start_unix_ms=1234567890000)

    def test_access_activation_auto_resolves_to_shared_trace_epoch(self) -> None:
        scenario = load_scenario(SCENARIOS / "shared-1x2-access.yaml")
        with tempfile.TemporaryDirectory() as directory:
            bundle = render_bundle(scenario, Path(directory) / "bundle", start_unix_ms=1234567890000)
            config_path = bundle.root / "configs" / f"{bundle.gnb_services[0]}.yaml"
            config = yaml.safe_load(config_path.read_text())
            self.assertEqual(config["ntn"]["trace"]["startUnixMs"], 1234567890000)
            self.assertEqual(config["ntn"]["access"]["activation_unix_ms"], 1234567890000)

    def test_mobility_renders_per_cell_gate_and_shared_trigger(self) -> None:
        scenario = load_scenario(SCENARIOS / "mobility-2cell-1ue.yaml")
        with tempfile.TemporaryDirectory() as directory:
            bundle = render_bundle(scenario, Path(directory) / "bundle", start_unix_ms=1234567890000)
            source = yaml.safe_load(
                (bundle.root / "configs" / f"{bundle.gnb_services[0]}.yaml").read_text()
            )
            target = yaml.safe_load(
                (bundle.root / "configs" / f"{bundle.gnb_services[1]}.yaml").read_text()
            )
            ue = yaml.safe_load(
                (bundle.root / "configs" / f"{bundle.ue_services[0]}.yaml").read_text()
            )
            self.assertFalse(source["ntn"]["access"]["enabled"])
            self.assertTrue(target["ntn"]["access"]["enabled"])
            self.assertEqual(target["ntn"]["access"]["activation_unix_ms"], 1234567890000)
            self.assertEqual(ue["gnbSearchList"], [scenario.topology.cells[0].ip, scenario.topology.cells[1].ip])
            self.assertEqual(ue["ntn"]["mobility"]["trigger_unix_ms"], 1234567890000)
            self.assertEqual(ue["ntn"]["mobility"]["source_gnb"], scenario.topology.cells[0].ip)
            self.assertEqual(ue["ntn"]["mobility"]["target_gnb"], scenario.topology.cells[1].ip)

    def test_legacy_pair_render_hashes_are_unchanged(self) -> None:
        expected = {
            1: "ef6b10c0291402628f25f322decb22aa939e31d9d361535b63223051b9562c78",
            2: "f73fc1ffbaf99b4a2093620b626eb23a38efed4296f71eb03fe7c312b3bf69e1",
        }
        for count, digest in expected.items():
            rendered = render_compose([pair(index) for index in range(1, count + 1)])
            self.assertEqual(hashlib.sha256(rendered.encode()).hexdigest(), digest)


if __name__ == "__main__":
    unittest.main()

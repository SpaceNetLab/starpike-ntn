from __future__ import annotations

import subprocess
import unittest
from unittest.mock import patch

from ueran_topology.runtime import _existing_subscribers


class TopologyRuntimeTests(unittest.TestCase):
    def test_existing_subscriber_query_returns_sorted_exact_imsis(self) -> None:
        response = subprocess.CompletedProcess(
            args=[],
            returncode=0,
            stdout='[{"imsi":"001019000000002"},{"imsi":"001019000000001"}]\n',
        )
        with patch("ueran_topology.runtime._run", return_value=response) as mocked:
            found = _existing_subscribers(["001019000000001", "001019000000002"])

        self.assertEqual(found, ["001019000000001", "001019000000002"])
        command = mocked.call_args.args[0]
        self.assertEqual(command[:6], ["docker", "exec", "mongo", "mongosh", "--quiet", "open5gs"])
        self.assertIn("001019000000001", command[-1])


if __name__ == "__main__":
    unittest.main()

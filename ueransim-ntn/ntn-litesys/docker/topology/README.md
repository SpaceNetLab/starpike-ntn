# UERANSIM-NTN topologies

Scenarios describe shared gNBs with multiple UEs and explicit multi-cell
associations. Use the [pair launcher](../README.md) for one-to-one pairs.

## Validate and render

Run from the repository root:

```bash
python3 ueransim-ntn/ntn-litesys/ueran_topology.py validate \
  ueransim-ntn/ntn-litesys/docker/topology/scenarios/shared-1x2.yaml

python3 ueransim-ntn/ntn-litesys/ueran_topology.py render \
  ueransim-ntn/ntn-litesys/docker/topology/scenarios/shared-1x2.yaml \
  --output-dir /tmp/ntn-shared-1x2
```

Validation checks node identities and associations. Rendering writes node
configuration, Compose files, and a resource manifest.

## Run records

Output defaults to `generated/`. Preflight checks container names and
subscriber IMSIs for collisions. The manifest identifies a run's resources
for status collection, logs, and teardown.

List commands with
`python3 ueransim-ntn/ntn-litesys/ueran_topology.py --help`.

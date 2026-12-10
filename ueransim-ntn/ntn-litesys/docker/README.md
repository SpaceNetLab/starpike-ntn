# UERANSIM-NTN containers

The static `docker-compose.yaml` runs one UE/gNB pair.
For trace-driven NTN scenarios, use the [scenario launcher](../README.md).

## Network setup

Configure Open5GS in `starpike/open5gs-docker/` from the repository root,
or `../../../starpike/open5gs-docker/` from this directory.
Match subscriber profiles, gNB addresses, and core routes to the scenario.
Static Compose and the multi-pair launcher use separate identity and
address configurations.

## Static one-pair deployment

With the core running, start from the repository root:

```bash
cd ueransim-ntn/ntn-litesys/docker
docker compose build
docker compose up -d
docker logs ntn_gnb
docker logs ntn_ue
docker exec ntn_ue ip address show uesimtun0
docker compose down
```

Check NG setup, registration, and PDU-session acceptance.
External traffic also requires UPF routing and NAT.

## Independent pairs

From the repository root:

```bash
cd ueransim-ntn/ntn-litesys
python3 ueran.py up --scenario docker/scenarios/ntn-regen-1pairs.yaml
python3 ueran.py status
python3 ueran.py logs 1
python3 ueran.py ping 1
python3 ueran.py down
```

The launcher writes Compose and node configuration to `docker/generated/`
and registers subscribers. gNB and UE addresses use separate ranges in
the Docker network.

## Larger deployments

Size the subnet, address pools, AMF/SMF/UPF peer limits, and bridge capacity
for the node count. Check memory, neighbor-table capacity, and inotify
limits. Pair allocation is configured in `ueran_cli/config.py` relative
to the backend source directory.

Keep generated configuration and UE/gNB/core logs for each run.
For shared cells and explicit associations, use the
[topology guide](topology/README.md).

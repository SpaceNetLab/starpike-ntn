# Environment setup

## Dependencies

| Component | Requirements |
| --- | --- |
| Host | Linux with SCTP and TUN support |
| Python tools | Python 3.10+ and [requirements.txt](../requirements.txt) |
| UERANSIM-NTN build | CMake 3.17+, a C++17 compiler, and `libsctp-dev` |
| Containers | Docker Engine and the Docker Compose plugin |
| OAI build | Dependencies in the [OAI build guide](../starpike/openairinterface5g/doc/BUILD.md) |

Run from the repository root:

```bash
REPO_ROOT="$PWD"
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
```

Cartopy downloads Natural Earth map data on first use. Populate its data
cache before generating maps offline.

## Open5GS core

Set the host address and network parameters in
`starpike/open5gs-docker/.env`:

```bash
cd "$REPO_ROOT/starpike/open5gs-docker"
docker compose -f sa-deploy.yaml build
docker compose -f sa-deploy.yaml up -d
docker compose -f sa-deploy.yaml ps
```

Match subscriber identities and authentication parameters between the UE
and core. See the [core deployment guide](../starpike/open5gs-docker/README.md).

## STARPIKE OAI-NTN

Build the gNB and UE:

```bash
cd "$REPO_ROOT/starpike/openairinterface5g/cmake_targets"
./build_oai --gNB --nrUE --ninja
```

For dual-mode container images, follow the
[OAI deployment guide](../starpike/deployment/docker/README.md).
Generate a one-pair configuration from the repository root:

```bash
python3 starpike/deployment/docker/generate-configs.py \
  --scenario starpike/deployment/docker/scenarios/scenario-regen-1pair.yaml \
  --output-dir /tmp/starpike-compose
```

Set trace, geometry, and timing parameters using the
[NTN configuration guide](oai_extension.md).

## UERANSIM-NTN

Build and run from `ueransim-ntn/ntn-litesys/` using the
[backend guide](../ueransim-ntn/ntn-litesys/README.md).
The [topology guide](../ueransim-ntn/ntn-litesys/docker/topology/README.md)
covers shared-cell and multi-cell scenarios.

## Check connectivity

Confirm gNB/core association, RRC connection, registration, PDU-session
acceptance, and the UE TUN address. Test traffic through that interface and
keep UE, gNB, and core logs with the scenario configuration.


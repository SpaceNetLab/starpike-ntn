# OAI-NTN container deployment

Run the commands below from the repository root on Linux with Docker
Compose. Install the [dependencies](../../../docs/env_setting.md) and
configure matching core and UE subscriber profiles.

## Generate a scenario

```bash
python3 starpike/deployment/docker/generate-configs.py \
  --scenario starpike/deployment/docker/scenarios/scenario-regen-1pair.yaml \
  --output-dir /tmp/starpike-compose
```

Regenerate configuration after moving the repository: trace bind mounts
use absolute host paths.

## Build and start

Build images from the included OAI source, start Open5GS, then launch the
UE/gNB pair:

```bash
REPO_ROOT="$PWD"
starpike/deployment/docker/launch.sh build
cd "$REPO_ROOT/starpike/open5gs-docker"
docker compose -f sa-deploy.yaml up -d
cd "$REPO_ROOT"
SCENARIO="$REPO_ROOT/starpike/deployment/docker/scenarios/scenario-regen-1pair.yaml" \
  starpike/deployment/docker/launch.sh up
# After the UE attaches:
starpike/deployment/docker/set_node.sh
starpike/deployment/docker/verify_traffic.sh
```

`set_node.sh` configures routing and NAT. Addresses and subscriber
credentials must match the [core](../../open5gs-docker/README.md).

## Scenario parameters

| Field | Purpose |
| --- | --- |
| `pairs:` | UE/gNB identities and associations |
| `mode:` | REGEN or TRANS templates |
| `pos_ue:` | UE ECEF coordinates |
| `sat_trace_file:` | Trace path inside the container |
| `traces_host_path:` | Host trace directory |
| `prop_delay`, `initial_fo`, `ntn_initial_time_drift` | Initial delay, frequency, and timing compensation |
| `uicc:` | Subscriber key, OPc, and AMF parameters |
| Execution controls | Mode selection and transition timing |

See `scenarios/scenario-regen-5pair.yaml` and the dual-mode scenarios in
the same directory.

## Logs and shutdown

Configuration is written to `starpike/deployment/docker/generated/`,
and logs to `starpike/deployment/docker/logs/`. Use `--output-dir` to
select a different configuration directory.

```bash
starpike/deployment/docker/launch.sh status
starpike/deployment/docker/launch.sh logs ue-1
starpike/deployment/docker/launch.sh down
```

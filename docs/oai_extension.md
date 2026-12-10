# OAI-NTN channel configuration

Satellite traces and endpoint geometry drive the RFSimulator channel and
NTN signaling. The gNB sends assistance information in SIB19; the UE
applies it through RRC, MAC, and PHY.

## Generate configuration

Run from the repository root:

```bash
python3 starpike/deployment/docker/generate-configs.py \
  --scenario starpike/deployment/docker/scenarios/scenario-regen-1pair.yaml \
  --output-dir /tmp/starpike-compose
```

The generator writes per-pair configuration and Compose files. Regenerate
them after moving the repository to update absolute trace mounts.

For native runs, copy templates from `starpike/deployment/conf/` and
replace `@REPO_ROOT@` with the absolute repository path.

## Match geometry and timing

1. Use the same REGEN/TRANS mode, satellite trace, and UE ECEF position in
   the gNB and UE channel models.
2. Match UE `position0` to the channel-model coordinates. TRANS also uses
   the feeder gNB position.
3. Initialize SIB19 position and velocity at the selected trace epoch:
   position / 1.3 and velocity / 0.06.
4. Set timing advance, drift, k-offset, and RFSimulator propagation delay
   for the geometry and numerology.
5. Calibrate the UE's initial frequency and time-drift compensation.
6. Cover the run duration with the trace and account for additional netem
   delay in the network configuration.

Use `starpike/simulation/leo-sim/calibrate_ntn.py` to inspect geometry and
initial compensation.

## Build and run

Install the [build dependencies](env_setting.md), then run:

```bash
cd starpike/openairinterface5g/cmake_targets
./build_oai --gNB --nrUE --ninja
```

The [deployment guide](../starpike/deployment/docker/README.md) covers
dual-mode images, scenarios, logs, and traffic checks.

## Source references

| Path | Function |
| --- | --- |
| `starpike/openairinterface5g/openair1/SIMULATION/TOOLS/random_channel.c` | Load orbital CSV data |
| `starpike/openairinterface5g/radio/rfsimulator/simulator.c` | Update geometry and channel state |
| `starpike/simulation/leo-sim/` | Generate traces and calibrate compensation |
| `starpike/deployment/conf/` | gNB and UE templates |

See [NTN data flow](oai_ntn_dataflow.md) for the path from trace inputs to
UE timing and frequency compensation.

# STARPIKE OAI-NTN

The OAI-NTN backend runs UE/gNB protocol stacks with satellite channels
and switches between full-emu and lite-sim execution. Mode-switching code
is in `openairinterface5g/watcher/`.

Start with [environment setup](../docs/env_setting.md), configure the
[Open5GS core](open5gs-docker/README.md), and follow the
[UE/gNB deployment guide](deployment/docker/README.md).

- `deployment/conf/`: gNB and UE templates.
- `deployment/docker/`: scenario generation, image builds, and launchers.
- `deployment/scripts/`: network-namespace setup and cleanup.
- `simulation/leo-sim/`: orbital traces, compensation calibration, and schedules.

Use the [trace tools](simulation/leo-sim/README.md) to prepare orbital inputs.
The [configuration guide](../docs/oai_extension.md) lists geometry and
timing settings; [NTN data flow](../docs/oai_ntn_dataflow.md) follows them
through the radio and protocol layers.

For lightweight access and multi-UE topologies, see
[UERANSIM-NTN](../ueransim-ntn/ntn-litesys/README.md).

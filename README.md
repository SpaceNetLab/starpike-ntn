# STARPIKE

![STARPIKE](docs/assets/starpike-logo.png)

STARPIKE is a 5G non-terrestrial network (NTN) emulation platform. It combines
full-stack OAI UE/gNB execution, full-emu/lite-sim switching, an Open5GS
core, and satellite-geometry-driven channels. UERANSIM-NTN provides
lightweight access and multi-UE scenarios.

Official repository: [https://github.com/SpaceNetLab/starpike-ntn](https://github.com/SpaceNetLab/starpike-ntn)

| Directory | Contents |
| --- | --- |
| [starpike/](starpike/README.md) | OAI-NTN, Open5GS, deployment tools, and orbital traces |
| [ueransim-ntn/](ueransim-ntn/README.md) | UERANSIM-NTN source and scenario launchers |
| [docs/](docs/env_setting.md) | Setup, channel configuration, and NTN data flow |

## Quick start

Use Linux, Python 3.10+, Docker, and Docker Compose.

```bash
git clone https://github.com/SpaceNetLab/starpike-ntn.git
cd starpike-ntn

python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
python starpike/deployment/docker/generate-configs.py \
  --scenario starpike/deployment/docker/scenarios/scenario-regen-1pair.yaml \
  --output-dir /tmp/starpike-compose
```

This generates a one-pair OAI configuration. Follow the
[OAI deployment guide](starpike/deployment/docker/README.md) to build images
and start the core and UE/gNB pair. For the lightweight backend, use the
[UERANSIM-NTN guide](ueransim-ntn/ntn-litesys/README.md).

## Documentation

- [Environment setup](docs/env_setting.md)
- [OAI-NTN configuration](docs/oai_extension.md)
- [NTN data flow](docs/oai_ntn_dataflow.md)

## License

Project-owned code is licensed under the [MIT license](LICENSE.md).
Bundled components retain the licenses in their respective directories.

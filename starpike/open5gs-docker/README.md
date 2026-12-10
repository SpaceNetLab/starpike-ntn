# Open5GS 5GC Docker deployment

Open5GS core containers for STARPIKE UE/gNB deployments, using
[Open5GS-Docker](https://github.com/herlesupreeth/docker_open5gs) build recipes.

## Configure

Use Linux with Docker Compose. Set `DOCKER_HOST_IP` in `.env` and check
the addresses and ports in `sa-deploy.yaml`.
The supplied credentials and subscriber profiles are for test deployments.

Match subscriber identities, keys, and routes with the
[OAI-NTN](../deployment/docker/README.md) or
[UERANSIM-NTN](../../ueransim-ntn/ntn-litesys/README.md) scenario.

## Build and start

Run from the repository root:

```bash
cd starpike/open5gs-docker
docker compose -f sa-deploy.yaml build
docker compose -f sa-deploy.yaml up -d
docker compose -f sa-deploy.yaml ps
```

Dockerfiles select the upstream sources and base images.
See [environment setup](../../docs/env_setting.md) for prerequisites.
`custom_deployments/` contains IMS, slicing, and UPF examples.

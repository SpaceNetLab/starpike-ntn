# UERANSIM-NTN: build and run

UE/gNB instances use Open5GS control and user planes with trace-driven
propagation, Doppler, timing assistance, and link abstraction.
Logs cover access, registration, PDU sessions, mobility, and recovery.

## Dependencies

Linux with SCTP and TUN support; Python 3.10+; CMake 3.17+; a C++17 compiler;
and SCTP development headers and libraries (`libsctp-dev`).
Container scenarios require Docker Compose and a running
[Open5GS core](../../starpike/open5gs-docker/README.md).
See [environment setup](../../docs/env_setting.md) for Python packages.

## Native build

Run from the repository root:

```bash
cmake -S ueransim-ntn/ntn-litesys -B /tmp/ueransim-ntn-build \
  -DCMAKE_BUILD_TYPE=Release -DNTN_TESTS=ON
cmake --build /tmp/ueransim-ntn-build --parallel 2
for test in /tmp/ueransim-ntn-build/tests/ntn/test_*; do "$test"; done
```

Outputs: `nr-gnb`, `nr-ue`, `nr-cli`, `cee_lite_daemon`, and `libdevbnd.so`.

## Container image

From the repository root:

```bash
cd ueransim-ntn/ntn-litesys/docker
docker compose build
```

## One pair

Run from `ueransim-ntn/ntn-litesys/` with the core configured and running:

```bash
python3 ueran.py up --scenario docker/scenarios/ntn-regen-1pairs.yaml
python3 ueran.py status
python3 ueran.py logs 1
python3 ueran.py ping 1
python3 ueran.py down
```

Check RRC connection, registration, PDU-session acceptance, and UE IP
assignment before sending traffic. `[NTN]` log records identify access
and channel events.

## Multiple pairs

```bash
python3 ueran.py up --scenario docker/scenarios/ntn-regen-10pairs.yaml \
  --batch-size 5 --batch-delay 10
python3 ueran.py status
python3 ueran.py down
```

`-i` starts core-side iperf3 and UE clients; `--iperf-duration` sets the
duration. Size the address pools and core/host resources for the pair count.

See [container configuration](docker/README.md) and
[explicit topologies](docker/topology/README.md).
Generated configuration and logs are stored under `docker/`.

Derived from [UERANSIM](https://github.com/aligungr/UERANSIM).

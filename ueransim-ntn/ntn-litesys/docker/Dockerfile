FROM ubuntu:jammy AS builder

ENV DEBIAN_FRONTEND=noninteractive

# TODO(bxhu): ASan for memory debugging — uncomment to enable
# `--build-arg ENABLE_ASAN=1` propagation into the build environment.
# See memory/project_ntn_litesys_delayqueue_race.md for the full toggle.
# ARG ENABLE_ASAN=
# ENV ENABLE_ASAN=${ENABLE_ASAN}

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        make g++ libsctp-dev lksctp-tools \
        cmake libssl-dev ca-certificates && \
    rm -rf /var/lib/apt/lists/*

WORKDIR /UERANSIM

COPY CMakeLists.txt makefile ./
COPY src/ ./src/
COPY tools/ ./tools/

RUN make build

FROM ubuntu:jammy

ENV DEBIAN_FRONTEND=noninteractive

# TODO(bxhu): ASan for memory debugging — re-add `libasan6` to the apt
# install list so the runtime image can host -fsanitize=address binaries.
# See memory/project_ntn_litesys_delayqueue_race.md.
RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        libsctp1 lksctp-tools iproute2 iptables \
        iputils-ping net-tools procps iperf3 && \
    apt-get autoremove -y && apt-get clean && \
    rm -rf /var/lib/apt/lists/*

WORKDIR /UERANSIM
COPY --from=builder /UERANSIM/build /UERANSIM/build

WORKDIR /UERANSIM/build

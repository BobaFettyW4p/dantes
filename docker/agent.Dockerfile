# Sandbox image for unattended coding agents (isengard `agent new --sandbox`): the base agent
# image plus the dantes toolchain, so an agent can configure, build and test without docker.
# Mirrors docker/dev.Dockerfile (also Debian trixie): the toolchain installs in the two files must
# be kept in sync, as must VCPKG_COMMIT, which also matches the "builtin-baseline" in vcpkg.json.
#
# Build from the repo root, after `agent image build` has produced the base image:
#   podman build -t dantes-agent -f docker/agent.Dockerfile .
# Use:
#   AGENT_IMAGE=dantes-agent agent new --sandbox BobaFettyW4p/dantes <name> "<task>"
ARG BASE_IMAGE=isengard-agent
FROM ${BASE_IMAGE}

USER root

ARG VCPKG_COMMIT=8f363bdc11359ede4bc51e5eb32a2617538049c8
ENV DEBIAN_FRONTEND=noninteractive

# The base image is Debian trixie (13), whose libstdc++ 14 provides <format> (cratchet's log.hpp,
# which dantes links, needs it; bookworm's libstdc++ 12 does not). Trixie has no Clang 18, so it
# comes from LLVM's apt repo. dev.Dockerfile (used by CI) is also Debian trixie and installs the
# same toolchain; keep the two installs in sync.
RUN mkdir -p /etc/apt/keyrings \
    && curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/keyrings/apt.llvm.org.asc \
    && echo "deb [signed-by=/etc/apt/keyrings/apt.llvm.org.asc] http://apt.llvm.org/trixie/ llvm-toolchain-trixie-18 main" \
         > /etc/apt/sources.list.d/llvm-18.list \
    && apt-get update && apt-get install -y --no-install-recommends \
      clang-18 clang-tidy-18 clang-format-18 libclang-rt-18-dev \
      cmake ninja-build pkg-config \
      zip unzip tar gdb \
    && rm -rf /var/lib/apt/lists/*

# The tree and binary cache are world-writable because the container runs as the host user
# mapped onto uid 1000.
ENV VCPKG_ROOT=/opt/vcpkg \
    VCPKG_FORCE_SYSTEM_BINARIES=1 \
    VCPKG_DISABLE_METRICS=1 \
    VCPKG_DEFAULT_BINARY_CACHE=/vcpkg-cache

RUN git clone https://github.com/microsoft/vcpkg.git ${VCPKG_ROOT} \
    && git -C ${VCPKG_ROOT} checkout ${VCPKG_COMMIT} \
    && ${VCPKG_ROOT}/bootstrap-vcpkg.sh -disableMetrics \
    && mkdir -p ${VCPKG_DEFAULT_BINARY_CACHE} \
    && chmod -R a+rwX ${VCPKG_ROOT} ${VCPKG_DEFAULT_BINARY_CACHE}

ENV CC=clang-18 \
    CXX=clang++-18

# Warm the binary cache with the project's dependencies so the agent's first configure is fast.
# cratchet comes from the overlay port, so the warm-up needs the port and its configuration too.
COPY vcpkg.json vcpkg-configuration.json /tmp/vcpkg-warm/
COPY ports /tmp/vcpkg-warm/ports
RUN ${VCPKG_ROOT}/vcpkg install --x-manifest-root=/tmp/vcpkg-warm \
      --x-install-root=/tmp/vcpkg-warm/installed \
    && rm -rf /tmp/vcpkg-warm \
    && chmod -R a+rwX ${VCPKG_ROOT} ${VCPKG_DEFAULT_BINARY_CACHE}
# The warm-up above runs as root and creates files under ${VCPKG_ROOT} (for example
# buildtrees/vcpkg-running.lock) after the earlier chmod, so the tree is made writable again
# here. Without it an agent running as uid 1000 cannot take vcpkg's lock and cannot configure.

USER node
WORKDIR /work

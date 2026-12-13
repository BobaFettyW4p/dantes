# Toolchain image shared by the Dev Container and CI.
# Pinned: Debian trixie, Clang 18 (LLVM apt repo), GCC 14 (build-essential), vcpkg at the same
# commit as the "builtin-baseline" in vcpkg.json (keep the two in sync).
# docker/agent.Dockerfile installs the same toolchain on top of the agent base image (also Debian
# trixie); the toolchain installs in the two files must be kept in sync.
FROM debian:trixie

ARG VCPKG_COMMIT=8f363bdc11359ede4bc51e5eb32a2617538049c8

ENV DEBIAN_FRONTEND=noninteractive

# Trixie has no Clang 18, so it comes from LLVM's apt repo (same key and source line as agent.Dockerfile).
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl \
    && mkdir -p /etc/apt/keyrings \
    && curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/keyrings/apt.llvm.org.asc \
    && echo "deb [signed-by=/etc/apt/keyrings/apt.llvm.org.asc] http://apt.llvm.org/trixie/ llvm-toolchain-trixie-18 main" \
         > /etc/apt/sources.list.d/llvm-18.list \
    && apt-get update && apt-get install -y --no-install-recommends \
      build-essential \
      clang-18 clang-tidy-18 clang-format-18 libclang-rt-18-dev \
      cmake ninja-build pkg-config \
      git python3 \
      zip unzip tar gdb \
    && rm -rf /var/lib/apt/lists/*

# vcpkg is checked out at the pinned commit. On aarch64 vcpkg cannot download its
# own cmake/ninja, so it must use the system ones.
ENV VCPKG_ROOT=/opt/vcpkg \
    VCPKG_FORCE_SYSTEM_BINARIES=1 \
    VCPKG_DISABLE_METRICS=1 \
    VCPKG_DEFAULT_BINARY_CACHE=/vcpkg-cache

RUN git clone https://github.com/microsoft/vcpkg.git ${VCPKG_ROOT} \
    && git -C ${VCPKG_ROOT} checkout ${VCPKG_COMMIT} \
    && ${VCPKG_ROOT}/bootstrap-vcpkg.sh -disableMetrics \
    && mkdir -p ${VCPKG_DEFAULT_BINARY_CACHE} \
    && chmod -R a+rwX ${VCPKG_ROOT} ${VCPKG_DEFAULT_BINARY_CACHE}

# Default compiler; CI overrides CC/CXX for the GCC leg.
ENV CC=clang-18 \
    CXX=clang++-18

WORKDIR /workspace

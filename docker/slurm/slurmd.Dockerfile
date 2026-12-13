# Compute node image. Build context is the repo root (compose sets it):
#   docker build -f docker/slurm/slurmd.Dockerfile .   (needs dantes-slurm-base built first)

# ---- dantes-builder: builds the dantes binaries with the `release` preset ----
# Toolchain mirrors docker/dev.Dockerfile; keep VCPKG_COMMIT in sync with it and vcpkg.json.
FROM ubuntu:24.04 AS dantes-builder
ARG VCPKG_COMMIT=8f363bdc11359ede4bc51e5eb32a2617538049c8
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential g++-13 gcc-13 clang-18 libclang-rt-18-dev \
      cmake ninja-build pkg-config \
      git curl zip unzip tar ca-certificates \
    && rm -rf /var/lib/apt/lists/*
ENV VCPKG_ROOT=/opt/vcpkg \
    VCPKG_FORCE_SYSTEM_BINARIES=1 \
    VCPKG_DISABLE_METRICS=1 \
    CC=clang-18 \
    CXX=clang++-18
RUN git clone https://github.com/microsoft/vcpkg.git ${VCPKG_ROOT} \
    && git -C ${VCPKG_ROOT} checkout ${VCPKG_COMMIT} \
    && ${VCPKG_ROOT}/bootstrap-vcpkg.sh -disableMetrics
WORKDIR /src
COPY . .
RUN (cmake --preset release -DDANTES_BUILD_TESTS=OFF \
      || { echo '##### vcpkg failure logs (temporary debugging) #####'; \
           for f in /opt/vcpkg/buildtrees/*/config-*-out.log /opt/vcpkg/buildtrees/*/config-*-rel-CMakeCache.txt.log /opt/vcpkg/buildtrees/*/config-*-rel-CMakeConfigureLog.yaml.log; do \
             [ -f "$f" ] && { echo "===== $f"; tail -n 60 "$f"; }; done; \
           echo '##### toolchain #####'; cmake --version | head -1; clang++-18 --version | head -1; g++ --version | head -1; \
           exit 1; }) \
    && cmake --build --preset release \
    && mkdir -p /out/bin \
    && find build/release/apps -maxdepth 2 -type f -executable -name 'dantes-*' -exec cp {} /out/bin/ \;

# ---- slurmd node ----
FROM dantes-slurm-base
COPY --from=dantes-builder /out/ /opt/dantes/
ENV PATH=/opt/dantes/bin:${PATH}
CMD ["slurmd", "-D"]

# Common base for the Slurm cluster images: Ubuntu LTS, the distro slurm-wlm packages and munge.
# Built as `dantes-slurm-base` (see docker-compose.slurm.yml); ctld/dbd/slurmd build FROM it.
# Multi-arch: all packages are available for linux/arm64 and linux/amd64.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

# Fixed uids so every container agrees on file ownership in shared volumes.
RUN groupadd --system --gid 990 munge \
    && useradd --system --uid 990 --gid munge --home-dir /var/lib/munge --shell /usr/sbin/nologin munge \
    && groupadd --system --gid 991 slurm \
    && useradd --system --uid 991 --gid slurm --home-dir /var/lib/slurm --shell /usr/sbin/nologin slurm

RUN apt-get update && apt-get install -y --no-install-recommends \
      munge slurm-wlm slurmdbd slurm-client \
      mariadb-client \
      ca-certificates procps iputils-ping \
    && rm -rf /var/lib/apt/lists/* \
    && mkdir -p /etc/slurm /var/spool/slurmctld /var/spool/slurmd /var/log/slurm \
                /run/munge /var/log/munge /var/lib/munge /data /results \
    && chown slurm:slurm /var/spool/slurmctld /var/log/slurm \
    && chown -R munge:munge /run/munge /var/log/munge /var/lib/munge /etc/munge \
    && chmod 0700 /etc/munge /var/lib/munge \
    && chmod 0755 /run/munge /var/log/munge

COPY slurm.conf cgroup.conf /etc/slurm/
COPY entrypoint.sh /usr/local/bin/dantes-entrypoint
COPY munge-init.sh /usr/local/bin/dantes-munge-init

# /etc/munge is a shared volume holding the key (generated on first start, never committed).
ENTRYPOINT ["/usr/local/bin/dantes-entrypoint"]

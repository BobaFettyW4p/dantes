#!/usr/bin/env bash
# Start munged (needs the shared key from the munge-key volume), then exec the daemon.
set -euo pipefail

for _ in $(seq 1 60); do
  [[ -s /etc/munge/munge.key ]] && break
  sleep 1
done
if [[ ! -s /etc/munge/munge.key ]]; then
  echo "entrypoint: /etc/munge/munge.key missing (munge-init did not run?)" >&2
  exit 1
fi

mkdir -p /run/munge
chown munge:munge /run/munge
setpriv --reuid=munge --regid=munge --clear-groups /usr/sbin/munged --force
for _ in $(seq 1 30); do
  munge -n >/dev/null 2>&1 && break
  sleep 1
done
munge -n >/dev/null

# cgroup scaffolding for slurmd 23.11 without systemd (see docker/slurm/cgroup.conf). slurmd
# makes /sys/fs/cgroup/system.slice/<node>_slurmstepd.scope and moves itself into it, but does
# not create the parent, and the slurmstepd processes it forks then look for the scope a second
# time below it. Pre-create both levels. Only possible where the cgroup mount is writable (the
# privileged compute nodes); elsewhere this is a no-op.
scope="system.slice/$(hostname)_slurmstepd.scope"
mkdir -p "/sys/fs/cgroup/${scope}/${scope}" 2>/dev/null || true

exec "$@"

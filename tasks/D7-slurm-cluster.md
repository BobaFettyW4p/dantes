---
id: d7
name: d7-slurm-cluster
repo: dantes
deps: [d1]
kind: human-verify
parallel: "D2–D6"
---
# D7: Slurm cluster in containers

> **Human-verify task.** The sandbox has no Docker or Podman, so an agent can't bring up the cluster. The agent writes everything and runs every check that doesn't need containers. A person runs the cluster checks marked 🧑 below on the server before merging.

## Goal
`docker compose -f docker-compose.slurm.yml up -d` brings up a working Slurm cluster (munge, slurmctld, slurmdbd with MariaDB, and 3 slurmd nodes), with accounting, array jobs and requeue working.

## Context
- The host is an Apple Silicon Mac. Images must build for `linux/arm64`, and `linux/amd64` in CI.
- Volumes:
  - `/data` is read-only on the compute nodes (bars).
  - `/results` is read-write and shared.
  - `/opt/dantes` holds the dantes binaries, read-only. A `dantes-builder` stage in the slurmd Dockerfile builds them with the `release` preset.
- This task can start before D6 exists. Test the cluster with a shell array job. The image just needs to build whatever `apps/` contains.

## Scope
- `docker/slurm/{base,ctld,slurmd,dbd}.Dockerfile`, based on Ubuntu LTS with the distro `slurm-wlm` packages, or a pinned source build if the distro version lacks something.
- `docker/slurm/slurm.conf`:
  - `ClusterName=dantes`, nodes `c[1-3]`, a partition `batch` (the default).
  - `SelectType=select/cons_tres`, `JobRequeue=1`, accounting through slurmdbd.
- `docker/slurm/slurmdbd.conf`.
- A shared munge key, generated at first start into a volume and never committed.
- `docker-compose.slurm.yml`, with healthchecks and a correct startup order (mariadb, then dbd, then ctld, then the slurmd nodes).
- `scripts/slurm-smoke.sh`: submits `sbatch --array=0-9 --wrap 'hostname; sleep 2'`, waits, and asserts that all 10 tasks are COMPLETED in `sacct`.
- README section: "Local Slurm cluster".

## Out of scope
The sweep CLI (D9), Kubernetes and Slinky (D14), and slurmrestd (D14).

## Acceptance criteria
- [ ] Agent: `docker compose -f docker-compose.slurm.yml config` is valid (or `podman-compose config`, if available), `hadolint` is clean where available, and `shellcheck scripts/slurm-*.sh` passes.
- [ ] 🧑 `sinfo` shows 3 idle nodes about 60 s after `up`.
- [ ] 🧑 The smoke script passes. `sacct` shows the array tasks spread across more than one node.
- [ ] 🧑 Stopping `c2` mid-job with `docker compose stop c2` requeues its running task (`--requeue`), which completes on another node. Script this in `scripts/slurm-requeue-test.sh`.
- [ ] 🧑 `down -v` followed by `up` works from scratch.

## Verify
```sh
docker compose -f docker-compose.slurm.yml up -d --build
docker compose -f docker-compose.slurm.yml exec slurmctld sinfo
./scripts/slurm-smoke.sh && ./scripts/slurm-requeue-test.sh
```

## Hand-off
- The service names (`slurmctld`, `c1`–`c3`), the volume mount points, and `/opt/dantes/bin` on the compute nodes.
- How to run a command on the controller: `docker compose -f docker-compose.slurm.yml exec -T slurmctld <cmd>`. D9 relies on this.

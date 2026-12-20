FROM dantes-slurm-base

# Submission host too: /results (rw) and /data (ro) are mounted by compose, and jobs are
# submitted from /results so slurm-<id>.out lands on the shared volume.
WORKDIR /results
CMD ["slurmctld", "-D"]

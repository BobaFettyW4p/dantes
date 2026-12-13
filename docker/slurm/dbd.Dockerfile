FROM dantes-slurm-base

# slurmdbd refuses to start unless its config is 0600 and owned by SlurmUser. The database
# password is substituted from $SLURM_DB_PASSWORD at start (see dbd-entrypoint.sh).
COPY --chown=slurm:slurm --chmod=0600 slurmdbd.conf /etc/slurm/slurmdbd.conf.in
COPY dbd-entrypoint.sh /usr/local/bin/dantes-dbd-entrypoint
RUN chmod 0755 /usr/local/bin/dantes-dbd-entrypoint
CMD ["/usr/local/bin/dantes-dbd-entrypoint"]

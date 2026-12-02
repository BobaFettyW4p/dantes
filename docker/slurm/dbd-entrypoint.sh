#!/usr/bin/env bash
set -euo pipefail

: "${SLURM_DB_PASSWORD:?SLURM_DB_PASSWORD must be set}"
umask 077
# '|' as sed delimiter; reject passwords that would break the substitution.
if [[ "${SLURM_DB_PASSWORD}" == *[\|\&\\]* ]]; then
  echo "SLURM_DB_PASSWORD must not contain | & or \\" >&2
  exit 1
fi
sed "s|@SLURM_DB_PASSWORD@|${SLURM_DB_PASSWORD}|" /etc/slurm/slurmdbd.conf.in > /etc/slurm/slurmdbd.conf
chown slurm:slurm /etc/slurm/slurmdbd.conf
chmod 0600 /etc/slurm/slurmdbd.conf
exec slurmdbd -D

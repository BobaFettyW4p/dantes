#!/usr/bin/env bash
# One-shot: create the shared munge key in the munge-key volume if it does not exist yet.
set -euo pipefail

key=/etc/munge/munge.key
if [[ ! -s "${key}" ]]; then
  umask 077
  head -c 1024 /dev/urandom > "${key}"
  echo "munge-init: generated ${key}"
fi
chown munge:munge /etc/munge "${key}"
chmod 0700 /etc/munge
chmod 0400 "${key}"

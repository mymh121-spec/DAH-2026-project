#!/usr/bin/env bash
set -euo pipefail
# The qdisc and link disappear when this private network namespace exits.
exec unshare --net bash -ec '
  ip link set lo up
  ip link add dev vcan0 type vcan
  ip link set vcan0 up
  python3 -m sil.kernel_tests
'

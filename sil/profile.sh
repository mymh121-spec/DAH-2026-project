#!/usr/bin/env bash
# Optional analysis on a disposable Linux host. Do not change host perf permissions.
set -euo pipefail
mkdir -p runtime
case "${1:-}" in
  memory)
    valgrind --leak-check=full --errors-for-leak-kinds=definite,indirect \
      --error-exitcode=1 --log-file=runtime/memcheck.log build/safety_tests
    cat runtime/memcheck.log
    ;;
  cpu)
    perf stat -e task-clock,context-switches,page-faults -o runtime/perf.txt \
      python3 -m sil.benchmark --soak --seconds "${2:-30}"
    cat runtime/perf.txt
    ;;
  *) echo "usage: bash sil/profile.sh memory|cpu [seconds]" >&2; exit 2 ;;
esac

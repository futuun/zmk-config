#!/usr/bin/env bash
# Builds and runs the hall_keys simulation on the host (any C compiler).
#   ./run.sh       results only
#   ./run.sh -v    with every log line
set -euo pipefail

cd "$(dirname "$0")"

out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

cc -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I ../../drivers ../../drivers/hall_keys.c sim.c -lm -o "$out/sim"
"$out/sim" "$@"

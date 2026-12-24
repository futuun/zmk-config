#!/usr/bin/env bash
# Builds and runs the key repeat tests on the host (any C compiler)
set -euo pipefail

cd "$(dirname "$0")"

out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

cc -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I ../../src ../../src/repeat_keys.c test.c -o "$out/test"
"$out/test"

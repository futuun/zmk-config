#!/usr/bin/env bash
# Build all firmware targets locally and collect the .uf2 files into ./firmware/
#
# Requires: west (uv tool), ninja (uv tool), Zephyr SDK (~/zephyr-sdk-*)
# Workspace must be initialized first: west init -l config && west update
set -euo pipefail

cd "$(dirname "$0")"

BOARD=nice_nano//zmk
OUT=firmware

# Shields per target; the first one names the build dir and the .uf2
TARGETS=(
    kyria_rev3_d_dongle
    kyria_rev3_d_left
    kyria_rev3_d_right
    settings_reset
)

mkdir -p "$OUT"

# Always build clean, incremental builds can keep stale Kconfig state
for shields in "${TARGETS[@]}"; do
    name=${shields%% *}
    echo "==> Building $name"
    west build -p -s zmk/app -d "build/$name" -b "$BOARD" -- \
        -DSHIELD="$shields" -DZMK_CONFIG="$PWD/config" \
        -DZEPHYR_TOOLCHAIN_VARIANT=zephyr
    cp "build/$name/zephyr/zmk.uf2" "$OUT/$name.uf2"
done

echo
echo "Firmware collected in $OUT/:"
ls -lh "$OUT"/*.uf2

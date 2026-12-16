#!/usr/bin/env bash
# Build the firmware locally and collect the .uf2 files into ./firmware/
#
#   ./build.sh          both halves and settings_reset
#   ./build.sh debug    both halves with USB logging and the key-scan
#                       bring-up aids (readings every second, settle sweep
#                       10 s after boot), as *_debug.uf2.
#                       Read them with: tio /dev/tty.usbmodem*
#
# Requires: west (uv tool), ninja (uv tool), Zephyr SDK (~/zephyr-sdk-*)
# Workspace must be initialized first: west init -l config && west update
set -euo pipefail

cd "$(dirname "$0")"

BOARD=xiao_ble//zmk
OUT=firmware
# Shield, key scan driver and board-level code
MODULES="$PWD/thirzy"

case "${1-}" in
    "")
        TARGETS=(thirzy_left thirzy_right settings_reset)
        SUFFIX=
        SNIPPETS=()
        DEBUG_CONFIG=()
        ;;
    debug)
        TARGETS=(thirzy_left thirzy_right)
        SUFFIX=_debug
        SNIPPETS=(-S zmk-usb-logging)
        DEBUG_CONFIG=(
            -DCONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS=1000
            -DCONFIG_KSCAN_HALL_MATRIX_SETTLE_SWEEP=y
        )
        ;;
    *)
        echo "usage: $0 [debug]" >&2
        exit 1
        ;;
esac

mkdir -p "$OUT"

# Always build clean, incremental builds can keep stale Kconfig state
for shield in "${TARGETS[@]}"; do
    name=$shield$SUFFIX
    echo "==> Building $name"
    west build -p -s zmk/app -d "build/$name" -b "$BOARD" ${SNIPPETS[@]+"${SNIPPETS[@]}"} -- \
        -DSHIELD="$shield" -DZMK_CONFIG="$PWD/config" -DZMK_EXTRA_MODULES="$MODULES" \
        -DZEPHYR_TOOLCHAIN_VARIANT=zephyr ${DEBUG_CONFIG[@]+"${DEBUG_CONFIG[@]}"}
    cp "build/$name/zephyr/zmk.uf2" "$OUT/$name.uf2"
done

echo
echo "Firmware collected in $OUT/:"
ls -lh "$OUT"/*.uf2

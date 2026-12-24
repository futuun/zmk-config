#!/usr/bin/env bash
# Build the firmware locally and collect the .uf2 files into ./firmware/
#
#   ./build.sh          both halves and settings_reset
#   ./build.sh debug    both halves with USB logging, and every 10 s the key
#                       readings, calibration and scan timing, and every
#                       100 ms the depth of pressed keys, as *_debug.uf2.
#                       Once a minute also how full each thread's stack got.
#                       Read them with: tio /dev/tty.usbmodem*
#   ./build.sh sweep    like debug, but twice a second every key's average
#                       reading and depth, and rest frozen: for measuring a
#                       switch against calipers, as *_sweep.uf2
#   ./build.sh strokes  logs every scan of the keys being pressed, for tuning
#                       rapid trigger, as *_strokes.uf2. The log holds
#                       everything you type
#   ./build.sh rate     the right half, sending mouse reports at rising rates to
#                       measure Bluetooth, as *_rate.uf2. Count them with
#                       thirzy/tests/report_rate/listen.swift
#   ./build.sh wipe     both halves that erase their settings (pairings,
#                       calibration) at every boot, as *_wipe.uf2. Flash,
#                       let them boot once, then flash the normal firmware.
#                       Unlike settings_reset they keep the keymap, so the
#                       bootloader keys still work with the case closed.
#   ./build.sh nrf54 [debug|sweep|strokes|rate|wipe]
#                       the same for the keyboard with XIAO nRF54LM20As.
#                       Flash with ./flash.sh nrf54; its logs come over the
#                       USB ports too, at 115200 baud
#
# Requires: west with jsonschema (uv tool), ninja (uv tool), Zephyr SDK 1.0
# (~/zephyr-sdk-*)
# Workspace must be initialized first: west init -l config && west update
set -euo pipefail

cd "$(dirname "$0")"

BOARD=xiao_ble//zmk
OUT=firmware
# Shield, key scan driver and board-level code; battery level and cutoff
MODULES="$PWD/thirzy;$PWD/battery"

NRF54=
if [[ ${1-} == nrf54 ]]; then
    NRF54=y
    shift
fi

case "${1-}" in
    "")
        TARGETS=(thirzy_left thirzy_right settings_reset)
        SUFFIX=
        SNIPPETS=()
        EXTRA_CONFIG=()
        ;;
    debug)
        TARGETS=(thirzy_left thirzy_right)
        SUFFIX=_debug
        SNIPPETS=(-S zmk-usb-logging)
        # Every 10 s: more often, USB logging itself delays the scan. Pressed
        # keys' depth every 100 ms: one short line, only while typing. ZMK's
        # own debug messages drown the key readings; drop the last line for them
        EXTRA_CONFIG=(
            -DCONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS=10000
            -DCONFIG_KSCAN_HALL_MATRIX_DEPTH_LOG_MS=100
            -DCONFIG_THREAD_ANALYZER=y
            -DCONFIG_THREAD_ANALYZER_AUTO=y
            -DCONFIG_THREAD_NAME=y
            -DCONFIG_LOG_PROCESS_THREAD_STACK_SIZE=1024
            -DCONFIG_ZMK_LOGGING_MINIMAL=y
        )
        ;;
    sweep)
        TARGETS=(thirzy_left thirzy_right)
        SUFFIX=_sweep
        SNIPPETS=(-S zmk-usb-logging)
        EXTRA_CONFIG=(
            -DCONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS=10000
            -DCONFIG_KSCAN_HALL_MATRIX_SWEEP_LOG_MS=500
            -DCONFIG_LOG_PROCESS_THREAD_STACK_SIZE=1024
            -DCONFIG_ZMK_LOGGING_MINIMAL=y
        )
        ;;
    strokes)
        TARGETS=(thirzy_left thirzy_right)
        SUFFIX=_strokes
        SNIPPETS=(-S zmk-usb-logging)
        EXTRA_CONFIG=(
            -DCONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS=10000
            -DCONFIG_KSCAN_HALL_MATRIX_STROKE_LOG=y
            -DCONFIG_LOG_BUFFER_SIZE=16384
            -DCONFIG_LOG_PROCESS_THREAD_STACK_SIZE=1024
            -DCONFIG_ZMK_LOGGING_MINIMAL=y
        )
        ;;
    rate)
        TARGETS=(thirzy_right)
        SUFFIX=_rate
        SNIPPETS=()
        EXTRA_CONFIG=(-DCONFIG_THIRZY_REPORT_RATE_TEST=y)
        ;;
    wipe)
        TARGETS=(thirzy_left thirzy_right)
        SUFFIX=_wipe
        SNIPPETS=()
        EXTRA_CONFIG=(-DCONFIG_ZMK_SETTINGS_RESET_ON_START=y)
        ;;
    *)
        echo "usage: $0 [nrf54] [debug|sweep|strokes|rate|wipe]" >&2
        exit 1
        ;;
esac

if [[ -n $NRF54 ]]; then
    BOARD=xiao_nrf54lm20a/nrf54lm20a/cpuapp
    [[ -n $SUFFIX ]] || TARGETS=(thirzy_left thirzy_right)
    SUFFIX=_nrf54$SUFFIX
    # Logs go to the serial port, so they need no USB snippet
    if [[ ${#SNIPPETS[@]} -gt 0 ]]; then
        SNIPPETS=()
        EXTRA_CONFIG+=(
            -DCONFIG_SERIAL=y
            -DCONFIG_CONSOLE=y
            -DCONFIG_UART_CONSOLE=y
            -DCONFIG_LOG=y
            -DCONFIG_LOG_BUFFER_SIZE=8192
        )
    fi
fi

mkdir -p "$OUT"

# What Zephyr 4.5 needs, see config/zephyr/patches.yml. Skips what is in already
west -q patch apply

# Always build clean, incremental builds can keep stale Kconfig state
for shield in "${TARGETS[@]}"; do
    name=$shield$SUFFIX
    echo "==> Building $name"
    west build -p -s zmk/app -d "build/$name" -b "$BOARD" ${SNIPPETS[@]+"${SNIPPETS[@]}"} -- \
        -DSHIELD="$shield" -DZMK_CONFIG="$PWD/config" -DZMK_EXTRA_MODULES="$MODULES" \
        -DZEPHYR_TOOLCHAIN_VARIANT=zephyr ${EXTRA_CONFIG[@]+"${EXTRA_CONFIG[@]}"}
    if [[ -z $NRF54 ]]; then
        cp "build/$name/zephyr/zmk.uf2" "$OUT/$name.uf2"
    fi
done

if [[ -n $NRF54 ]]; then
    exit
fi

echo
echo "Firmware collected in $OUT/:"
ls -lh "$OUT"/*.uf2

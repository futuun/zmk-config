#!/usr/bin/env bash
# Flash a .uf2 onto a XIAO in bootloader mode (double-tap reset, or the
# &bootloader key on that half's SYSTEM layer).
#
#   ./flash.sh left|right [debug|sweep|wipe]   firmware/thirzy_<half>[_debug|_sweep|_wipe].uf2
#   ./flash.sh reset                     firmware/settings_reset.uf2
#   ./flash.sh path/to/file.uf2
#   ./flash.sh nrf54 [debug|sweep|wipe]  build/thirzy_right_nrf54[_...], through
#                                        the XIAO's on-board debugger
#
# Avoids Finder's spurious "error code -36": the bootloader reboots the
# instant the last UF2 block lands, while macOS is still writing metadata
# (._* AppleDouble files, .DS_Store). We copy with cp -X (no xattrs) and
# treat the volume disappearing as the real success signal.
set -euo pipefail

cd "$(dirname "$0")"

usage() {
    echo "usage: $0 left|right|nrf54 [debug|sweep|wipe] | reset | file.uf2" >&2
    exit 1
}

case "${1-}" in
    left | right)
        case "${2-}" in
            "") UF2=firmware/thirzy_$1.uf2 ;;
            debug | sweep | wipe) UF2=firmware/thirzy_$1_$2.uf2 ;;
            *) usage ;;
        esac
        ;;
    nrf54)
        case "${2-}" in
            "") BUILD=build/thirzy_right_nrf54 ;;
            debug | sweep | wipe) BUILD=build/thirzy_right_nrf54_$2 ;;
            *) usage ;;
        esac
        [[ -d $BUILD ]] || { echo "$BUILD not found -- run ./build.sh nrf54 first" >&2; exit 1; }
        # Without --erase: a fully erased chip can fail to take the next flash
        # (Seeed-Studio/platform-seeedboards#69). The wipe build clears settings
        exec west flash --no-rebuild -d "$BUILD" --verify
        ;;
    reset) UF2=firmware/settings_reset.uf2 ;;
    *.uf2) UF2=$1 ;;
    *) usage ;;
esac

[[ -f $UF2 ]] || { echo "$UF2 not found -- run ./build.sh first" >&2; exit 1; }

# The bootloader drive's name differs between XIAO variants (XIAO-SENSE,
# XIAO-BOOT, ...), so look for a UF2 drive whose info file names a XIAO
find_volume() {
    local info
    for info in /Volumes/*/INFO_UF2.TXT; do
        if [[ -f $info ]] && grep -qi xiao "$info"; then
            dirname "$info"
            return 0
        fi
    done
    return 1
}

if ! VOLUME=$(find_volume); then
    echo "Waiting for a XIAO bootloader drive -- double-tap reset on the XIAO..."
    until VOLUME=$(find_volume); do sleep 0.5; done
fi

echo "==> Flashing $UF2 to $VOLUME"
# The device reboots mid-copy once the firmware is fully received, so cp's
# final flush may fail with an I/O error -- expected, not a failure.
cp -X "$UF2" "$VOLUME/" 2>/dev/null || true

# Volume gone = bootloader accepted the image and rebooted.
for _ in {1..20}; do
    [[ -d $VOLUME ]] || { echo "Done -- device rebooted."; exit 0; }
    sleep 0.5
done

echo "$VOLUME is still mounted -- flash may not have completed." >&2
exit 1

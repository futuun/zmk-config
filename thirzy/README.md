# Thirzy firmware

ZMK module for the Thirzy, the 36-key Hall-effect split (rev 1): the shield,
the key scan driver, the LED driver and the low-battery cutoff. Keymap and
preferences live in `config/` (`thirzy.keymap`, `thirzy.conf`,
`thirzy_right.conf`). How the boards are wired, and why:
`notes/zmk-firmware-brief.md` in the keyboard repo.

The right half is the split central and pairs with the Mac as "Thirzy";
the mouse keys are on it, so their behaviors run where the keymap does. The
left half is a peripheral.

## Build and flash

```sh
./build.sh                 # firmware/thirzy_left.uf2, thirzy_right.uf2, settings_reset.uf2
./flash.sh left            # or right, reset; double-tap the XIAO's reset first,
                           # or use &bootloader on that half's SYSTEM layer
thirzy/tests/hall_keys/run.sh   # key logic against simulated switches, on the Mac
```

To forget pairings and calibration (after swapping which half is central, or
when the halves won't pair): `./build.sh wipe`, flash both halves with
`./flash.sh left wipe` / `right wipe`, let them boot once, then flash the
normal firmware. Forget "Thirzy" on the Mac first and pair it again after.

## Files

| Path | What |
|---|---|
| `boards/shields/thirzy/` | Shield: transform, physical layout, ADC channels, pins per half |
| `drivers/kscan_hall_matrix.c` | Scan: column EN lines, SAADC, scan thread, settings, bring-up logs |
| `drivers/hall_keys.c` | Readings to presses and per-key calibration. No hardware, so it runs on the host too |
| `drivers/led_matrix.c` | IS31FL3733: kept in software shutdown, follows the LED switch |
| `src/battery_cutoff.c` | Below 3.4 V on battery: columns off, LEDs off, System OFF |
| `src/behavior_hall_recalibrate.c` | `&hall_cal` |
| `src/analog_mouse.c`, `src/behavior_analog_mouse.c` | `&amv` / `&asc`: cursor and scroll speed from key depth |
| `tests/hall_keys/` | Host simulation of `hall_keys.c` |

## Key feel

Each key presses at one depth (`actuation-um`, default 2.0 mm), and releases
once it rises `release-hysteresis-um` (0.2 mm) above that. Both are set in
`config/thirzy.keymap` (`&kscan0 { ... }`). The other knobs are in
`dts/bindings/kscan/thirzy,kscan-hall-matrix.yaml`. No rapid trigger yet.

Depths become reading thresholds through a dipole model of the switch magnet
(field ~ 1/distance³, the magnet 7.8 mm from the sensor at rest, fitted to a
Jade Pro through 1.6 mm FR4). In the simulation, a real distance of 7.4 or
8.2 mm moves the actuation point by about ±0.1 mm. The bench will tell how
well it fits the Jade Max.

## Mouse

`&amv` moves the cursor and `&asc` scrolls while a key is held, faster the
deeper it goes: 10% of full speed at the actuation depth, full speed 0.2 mm
above bottom-out. Full speeds are the `AMV_MAX` / `ASC_MAX` defines in
`config/thirzy.keymap` (FUNCTION layer); the curve is in
`dts/bindings/input/thirzy,analog-mouse.yaml`. Each runs on the half its key
is on; the left half's movement would reach the right over a
`zmk,input-split`.

## Calibration

It runs by itself:

- **Rest**: measured at boot, so keep your hands off the keys while a half
  boots. A key held at boot sorts itself out 0.3 s after it's let go.
  Afterwards rest follows slow drift. A finger resting part-way down doesn't
  move it.
- **Bottom-out**: learned from the deepest press and saved to flash (once,
  60 s after it changes). Until a key has been pressed down fully once, it
  presses a little early (about 1.5 mm), never late.
- **Polarity**: from which side of zero field a released key reads, so
  either magnet orientation works.
- **`&hall_cal`** (SYSTEM layer): forgets every bottom-out and measures rest
  again, on both halves, 0.5 s after the key is let go. Press every key down
  fully once afterwards. Use it after changing switches or the case. The
  wipe firmware forgets them too, along with the pairings.

A sensor that reads ~0 V (missing, dead, or a broken EN line) never presses,
and gets logged.

## Bring-up

`./build.sh debug` builds both halves with USB logging and the bring-up
aids, as `firmware/thirzy_*_debug.uf2` (`./flash.sh left debug`). Read the
log with `tio /dev/tty.usbmodem*`. Each half logs over its own USB.

| Brief §10 item | What the debug build gives |
|---|---|
| Settle time, incl. the first column after idle | 10 s after boot (scanning pauses ~30 s): mean and p-p of each row after 0–200 µs, with 1 ms and 100 ms since the column was last on. Set `settle-us` where the means stop moving |
| Noise at rest | Every second: `raw` (latest reading), `p-p` (max − min over that second), `um` (depth), grouped by column, K1…K18 |
| Neighbour crosstalk | Same lines: bottom out one key and watch its neighbours' `raw` |
| VDD/4 vs internal reference | Change the `channel@1..3` nodes in `thirzy.dtsi`, and `zero-field` to 1877 for the 0.6 V reference with 1/6 gain |
| COL5 with and without the cell | `raw` of K13–K15 |
| LED orientation | Remove `CONFIG_THIRZY_LED_MATRIX=n` from `config/thirzy.conf` and add `CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL=y`: pixel (CS9, SW1) lights while the LED switch is on and must be the top-left |
| LED_EN follows SW3 | `LED switch on/off` in the log |
| Battery on battery vs USB without cell | ZMK's battery log lines (every 60 s, so the 25 ms 3.8/4.2 V alternation won't show) |

At boot it also logs every key's `rest` and `range`: a negative range means
south pole down, -1 means no sensor output. It warns about keys that read
close to zero field (no switch?).

## Choices worth knowing

- **No sleep.** Analog keys can't wake the board from System OFF. When idle
  it scans at 100 Hz after 10 s (0.3 mA of sensor current instead of 3.2).
  Only the low-battery cutoff uses System OFF; reset, the power switch or
  USB power wakes it.
- **Charging at 100 mA** (P0.13 low; the XIAO's default is 50 mA). The
  charger stops after ~10 h, so a plug-in tops up ~1.1 Ah instead of ~0.5 Ah.
  To go back to 50 mA, remove the `charge-current` hog in `thirzy.dtsi`.
- **The battery divider stays on** (P0.14 held low, ~2.8 µA): Seeed warns
  that P0.14 must be low while charging, and ZMK's driver would let go of it
  between samples.
- **The scan busy-waits** for the 50 µs settle time, ~30% CPU at 1 kHz.
  Moving it to TIMER + PPI comes after the bench numbers, as the brief says.
- **Behaviors that run on both halves** need node names of 8 characters or
  less: ZMK's BLE split sends them by name in a 9-byte field.

## Not done yet

- Anything drawn on the LED matrix (the chip stays off).
- Rapid trigger, per-key depth, analog features.
- The TIMER + PPI scan.
- The nRF54LM20A XIAO (ZMK doesn't support it yet).

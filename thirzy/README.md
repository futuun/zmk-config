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
| `src/indicator.c` | Status light on the XIAO's RGB LED, until the LED matrix can take over |
| `src/behavior_hall_recalibrate.c` | `&hall_cal` |
| `src/analog_mouse.c`, `src/behavior_analog_mouse.c` | `&amv` / `&asc`: cursor and scroll speed from key depth |
| `tests/hall_keys/` | Host simulation of `hall_keys.c` |
| `tools/hall_log.py` | Debug log to a table per key, and its events |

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
is on, and only the right half sends movement to the host, so mouse keys go
on the right.

## Calibration

It runs by itself:

- **Rest**: measured at boot, so keep your hands off the keys while a half
  boots: a key held then keeps a wrong rest until `&hall_cal` (it never
  presses by itself). Afterwards rest follows only slow drift, so a finger
  resting on a key, or a magnet or a flexing plate pulling a reading down,
  doesn't move it.
- **Bottom-out**: learned from the deepest press and saved to flash (once,
  60 s after it changes). Until a key has been pressed down fully once, it
  presses a little early (about 1.5 mm), never late.
- **Polarity**: from which side of zero field a released key reads, so
  either magnet orientation works.
- **Switches**: a key that reads zero field has no switch on it (taken out
  while on, or missing at boot) and types nothing; the XIAO's LED blinks
  yellow once. After putting a switch in, hold it down: the LED blinks blue,
  turns solid blue after 3 s, and once you let go the key takes its rest,
  bottom-out and polarity from that and the LED blinks green (red: it still
  reads no switch).
- **`&hall_cal`** (SYSTEM layer): forgets every bottom-out and measures rest
  again, on both halves, 0.5 s after the key is let go, then blinks green.
  Keep your hands off the keys meanwhile, as at boot. Press every key down
  fully once afterwards. Use it after changing the case or plate, after
  pulling switches (a puller presses the keys harder than typing, which
  stretches their learned bottom-out), or if a key ever misbehaves. The wipe firmware forgets them too, along with the
  pairings.

A sensor that reads ~0 V (missing, dead, or a broken EN line) never presses,
and gets logged.

## Bring-up

`./build.sh debug` builds both halves with USB logging and the bring-up
aids, as `firmware/thirzy_*_debug.uf2` (`./flash.sh left debug`). Read the
log with `tio /dev/tty.usbmodem*`. Each half logs over its own USB.

| Brief §10 item | What the debug build gives |
|---|---|
| Settle time, incl. the first column after idle | Done on rev 1: 50 µs (`settle-us` in the kscan binding). The sweep that measured it is in git history |
| Noise at rest | Every 10 s: `raw` (latest reading), `p-p` (max − min over those 10 s), `um` (depth), grouped by column, K1…K18; `sigma` in the calibration below |
| Zero field per sensor | Take a switch out and watch its `raw`: it should read within 40 of 2048 (`NO_MAGNET_BAND` in `hall_keys.c`), or the key won't notice that its switch is gone. The LED blinks yellow when it does |
| Neighbour crosstalk | Same lines: bottom out one key and watch its neighbours' `raw` |
| VDD/4 vs internal reference | Change the `channel@1..3` nodes in `thirzy.dtsi`, and `zero-field` to 1877 for the 0.6 V reference with 1/6 gain |
| COL5 with and without the cell | `raw` of K13–K15 |
| LED orientation | Remove `CONFIG_THIRZY_LED_MATRIX=n` from `config/thirzy.conf` and add `CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL=y`: pixel (CS9, SW1) lights while the LED switch is on and must be the top-left |
| LED_EN follows SW3 | `LED switch on/off` in the log |
| Battery on battery vs USB without cell | ZMK's battery log lines (every 60 s, so the 25 ms 3.8/4.2 V alternation won't show) |

Every 10 s it also logs each key's `rest`, `bott` (reading at bottom-out, 0
until the key has been pressed down fully once), `range` and `sigma` (noise
at rest as a standard deviation, in tenths of a count; 0 until measured),
then the scan timing: the average and longest time in a scan, how late the
scan thread woke up at most, and how many scans started late. Logging more
often than every 10 s delays the scans itself. A negative range means
south pole down, -1 means no sensor output or no switch. A key also logs its
rest, bottom-out and range when a full press changes them, and when its
switch comes back. It warns about keys that read close to zero field (no
switch). ZMK's own debug messages are off in this build
(`CONFIG_ZMK_LOGGING_MINIMAL` in `build.sh`).

Save the log with `tio -L --log-file left.log /dev/tty.usbmodem…`, then
`thirzy/tools/hall_log.py left.log` turns it into a table per key (with the
distance ratio r and the magnet distance it implies) and a list of events.
`--compare a.log b.log` puts two logs' last tables side by side.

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

## Other ZMK Hall-effect code

Compared on 2026-12-19 by reading the code of
[petejohanson/analog-matrix-module](https://github.com/petejohanson/analog-matrix-module)
@ a2c73ed (EC and HE matrix drivers) and
[cr3eperall/zmk-feature-hall-effect](https://github.com/cr3eperall/zmk-feature-hall-effect)
@ 5ecb125 (key heights as input events, then input processors for actuation,
rapid trigger, SOCD, mouse and gamepad).
[Palpatineli/zmk-depth-mod](https://github.com/Palpatineli/zmk-depth-mod)
@ fe3edea scans the same wiring as this module, with calibration fixed at
build time.

**Scan.** Pete's HE driver reads the sensors through analog muxes. It picks
one by setting its select pin as an input, which only works through the
module's mux GPIO driver, and reads at once, with no settle time. cr3e's
`he,kscan-direct-pulsed` can switch an EN line per column, but it waits for
the sensors with `k_usleep` (whole 30.5 µs kernel ticks) on the system work
queue, and sends every key's height through the input subsystem on every
scan. This module busy-waits the exact settle time on its own thread, reads
a column's rows in one SAADC scan, and keeps a steady scan rate.

**Calibration.**

| | This module | Pete's | cr3e's |
|---|---|---|---|
| Before calibrating | types; presses early until a key has bottomed out once | nothing presses, unless values are in devicetree | heights are off until min/max are in devicetree |
| How | by itself while typing; `&hall_cal` | shell: press every key once, then save | debug build prints readings; copy min/max into devicetree |
| Key held at boot | keeps a wrong rest until `&hall_cal` | pressed | pressed |
| Drift | rest follows; SAADC recalibrated every 5 min | none; SAADC calibrated once | none; SAADC calibrated at enable |
| Magnet polarity | per key, automatic | one flag for the matrix, found while calibrating | per group, set by hand |
| Dead sensor | never presses, logged | not detected | not detected |
| Switch swapped while on | silent until held down 3 s | fine if it matches the calibration | fine if it matches the calibration |
| Noise | fixed margins | per-key noise sets the minimum hysteresis; a press needs 2 scans in a row | 50 Hz low-pass on every key (~4.5 ms delay) |
| Presses in one scan | deepest first | scan order | scan order |
| Kept in flash | bottom-out and polarity per key | rest, bottom-out and noise per key | nothing |
| Depth for behaviors | yes, set before the press goes out | no | heights as input events |

With magnets whose reading falls on a press, a sensor that drops out reads
as a held key in both: Pete's inverts the whole matrix (0 V becomes full
scale), and cr3e's clamps the height to 0. Pete's `trigger-percentage` is a
share of the reading, not of the travel: 50% is ~2.6 mm of 3.5 on these
switches.

**Mouse.** cr3e's mouse forwarder gets the full travel, since it never
needs a key press, but it needs a second keymap of input processors for
each layer. `&amv`/`&asc` are behaviors in the normal keymap. Neither module
has a low-battery cutoff, and ZMK doesn't either.

### Bugs noticed while reading

Not verified with a build or test yet.

- Pete's: `trigger-percentage` counts from bottom-out in the code
  (`zmk_analog_matrix.c:424-430`) but from the top in its docs. At 88-89,
  which its build check allows (the check stops at 90, its message says 95),
  the release point falls below rest, so a pressed key never releases.
- cr3e's: in `input_processor_adjustable_actuation.c:132-148`, every loop
  pass ends in `break` or `continue` before the code for extra actuation
  points, so they never fire. `(2 << resolution) - 1` should be
  `(1 << resolution) - 1` (`adc_direct.c:50`, `adc_multiplexer.c:52`). The
  rapid trigger never sets `enabled` in its `malloc`ed key states.

## Not done yet

- Anything drawn on the LED matrix (the chip stays off).
- Rapid trigger, per-key depth, analog features.
- The TIMER + PPI scan.
- The nRF54LM20A XIAO (ZMK doesn't support it yet).

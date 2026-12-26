# Thirzy firmware

ZMK module for the Thirzy, the 36-key Hall-effect split (rev 1): the shield,
the key scan and the analog mouse. The battery level and the low-battery cutoff
are a module of their own, `battery/`.
Keymap and preferences live in `config/` (`thirzy.keymap`, `thirzy.conf`,
`thirzy_right.conf`). How the boards are wired, and why:
`notes/zmk-firmware-brief.md` in the keyboard repo.

The right half is the split central and pairs with the Mac as "Thirzy"
("Thirzy 54" with nRF54 XIAOs). The keymap and the mouse run there; the left
half is a peripheral.

## Build and flash

```sh
./build.sh                      # firmware/thirzy_left.uf2, thirzy_right.uf2, settings_reset.uf2
./build.sh debug                # with USB logs, *_debug.uf2 (also: sweep, strokes, rate, wipe)
./flash.sh left                 # or right, reset; or e.g. left debug
./build.sh nrf54                # the keyboard with nRF54 XIAOs, see PLAN-nRF54.md; or e.g. nrf54 debug
./flash.sh nrf54 left           # or right; or e.g. nrf54 left debug
thirzy/tests/hall_keys/run.sh   # key logic against simulated switches, on the Mac
```

To flash, double-tap the XIAO's reset first, or use `&bootloader` on that
half's SYSTEM layer.

To forget pairings and calibration (after swapping which half is central, or
when the halves won't pair): `./build.sh wipe`, flash both halves with
`./flash.sh left wipe` / `right wipe`, let them boot once, then flash the
normal firmware. Forget "Thirzy" on the Mac first and pair it again after.

## Files

| Path | What |
|---|---|
| `docs/key-feel.md` | Actuation, rapid trigger and SOCD: settings for every key and per layer |
| `docs/key-repeat.md` | Speed of key repeat, mouse and scrolling: settings for every key and per layer |
| `docs/3d-mouse.md` | Moving a 3D view in CAD with the keys |
| `docs/gamepad.md` | Gamepad sticks, triggers and buttons on the keys |
| `boards/shields/thirzy/` | Shield: transform, physical layout, pins per half; its `boards/` has what depends on the XIAO |
| `drivers/kscan_hall_matrix.c` | Scan: column EN lines, the SAADC with a TIMER and a PPI channel, scan thread, settings, debug logs |
| `drivers/hall_keys.c` | Readings to presses and per-key calibration. No hardware, so it runs on the host too |
| `drivers/scan_voltage.c` | The nRF52's battery voltage for `battery/`, read by the key scan |
| `src/indicator.c` | Status light on the XIAO's RGB LED |
| `src/key_lists.c` | Settings per key and layer, from the lists in the keymap |
| `src/key_repeat.c`, `src/repeat_keys.c` | Repeats held keys |
| `src/behavior_hall_recalibrate.c` | `&hall_cal` |
| `src/analog_mouse.c`, `src/behavior_analog_axis.c` | `&ax`: cursor, scroll and 3D movement from key depth |
| `src/analog_stick.c`, `src/gamepad.c` | The gamepad: stick positions from key depth, and the device the computer sees |
| `src/space_mouse.c` | The 3D mouse the computer sees, in a SpaceMouse's format |
| `src/hid_device.c`, `src/behavior_button_press.c` | What the gamepad and 3D mouse share: their Bluetooth services, and `&bp` for their buttons |
| `src/behavior_analog_speed.c` | `&spd`: hold for slower or faster repeat, mouse and scrolling |
| `tests/hall_keys/` | Host simulation of `hall_keys.c` |
| `tests/key_repeat/` | Host tests of `repeat_keys.c` |
| `tools/hall_log.py` | Debug log to a table per key, and its events |
| `tools/settle_sweep.py` | One-off firmware measuring the sensors' settle after EN, and a reader for its log |

## Key feel

Set in `config/thirzy.keymap`; `docs/key-feel.md` explains how.

No key presses closer to rest than 9 times its noise, or releases closer
than 6 times. That's about 8% and 6% of the travel, or 14% and 10% for an
nRF54 half on USB power, whose readings are noisier.
Rapid trigger's smallest step also doubles there: about 11% instead of 5%
for a key pressed to 40%.

The percentage comes from a model of the switch magnet (field ~
1/distance³) fitted to each key's own rest and bottom-out readings, so keys
whose magnets are stronger, weaker or further away still press at the same
point. The fit counts from the sensor's zero field: 2048, or the sensor's
own once its switch has been out for 5 s.

## Mouse

`&ax` moves the cursor, scrolls or moves a 3D view while a key is held,
faster the deeper it goes. `docs/key-repeat.md` explains how to set their speed. The
curve, an optional boost for keys held deep, and their defaults are in
`dts/bindings/input/thirzy,analog-mouse.yaml`.

The FUNCTION layer sets these keys' actuation to 0, as shallow as noise
allows, so the movement starts early. They work on both halves.

## Calibration

It runs by itself:

- **Rest**: measured at boot, so keep your hands off the keys while a half
  boots. A key held then keeps a wrong rest (it presses deeper than it
  should, or not at all) until the half restarts or `&recal`. Afterwards
  rest follows only slow drift, so a finger resting on a key, or a magnet
  pulling a reading down, doesn't move it.
- **Bottom-out**: the deepest press so far, saved to flash. Until a key has
  been pressed down fully once, it presses a little early, never late.
- **Polarity**: from which side of zero field a released key reads, so
  either magnet orientation works.
- **Noise**: measured per key whenever it sits still for 5 s. It sets how
  shallow the key can press.
- **Switches**: a key that reads zero field has no switch on it (taken out,
  or missing at boot) and types nothing; the XIAO's LED blinks yellow once.
  After putting a switch in, hold it down: the LED blinks blue, turns solid
  blue after 3 s, and once you let go the key takes its rest, bottom-out
  and polarity from that and blinks green (red: still no switch). Left out
  for 5 s, away from the board, the key also measures its sensor's own zero
  field.
- **`&recal`** (SYSTEM layer, runs `&hall_cal`): once its key is up, it
  returns to the base layer, and half a second later both halves forget
  every bottom-out, measure rest again and blink green. Keep your hands off
  the keys, as at boot, then press every key down fully once. Use it after changing the
  case or plate, after pulling switches (a puller presses harder than
  typing, which stretches bottom-outs), or if a key misbehaves.

A sensor that reads ~0 V (missing, dead, or a broken EN line) never presses,
and gets logged.

## Debug builds

`./build.sh debug` logs over USB, each half over its own:

- every 10 s, grouped by column (K1…K18): each key's latest reading
  (`raw`), its noise over those 10 s (`p-p`, max − min) and depth (`depth`,
  percent), its calibration (`rest`, `bott`, `range`, `sigma` in tenths of a
  count, `zero`), its actuation and rapid trigger (`act`, `rapid`, percent), and
  the scan timing. -1
  means no sensor output or no switch; a negative range means south pole
  down.
- every 100 ms while keys are pressed, how deep each went (`down K5 63%`).
- a line whenever a key's bottom-out grows, its switch goes or comes back,
  or it measures its zero field.

`./build.sh sweep` drops the 100 ms lines and adds every key's half-second
average (`avg10`) and depth (`dep10`), both in tenths, with rest frozen: for
measuring a switch. Use plastic calipers or a spacer: steel jaws bend the
field.

`./build.sh strokes` logs every scan of the keys being pressed, for tuning
rapid trigger. Such a log holds everything typed meanwhile.

Save a log with `tio -L --log-file left.log /dev/tty.usbmodem…`, then
`thirzy/tools/hall_log.py left.log` turns it into a table per key and a list
of events; `--compare a.log b.log` puts two side by side. For an nRF54 log add
`--zero 2517`, and `--half left` or `right`.

Brief §10 items still open:

| Check | How |
|---|---|
| Neighbour crosstalk | Bottom out one key and watch its neighbours' `raw` |
| COL5 with and without the cell | `raw` of K13–K15 |

Done on rev 1: settle time 50 µs (`settle-us`; the sweep that measured it is
in git history), noise σ 2.3–2.8 counts per key, the VDD/4 reference (the
internal 0.6 V one came out ~55% noisier), and zero fields within 14 of
2048 on the sensors measured so far. From a 4.2 V to a 3.08 V cell, noise,
settling and resting values stay the same.

## Known limits

Works most of the time:

- Keys held while a half boots or recalibrates keep a wrong rest, until a
  restart or `&recal`.
- Something that pulls a key's reading down for a while (a magnet, steel
  tools) leaves its rest alone, but something that pushes it past the press
  point types.
- Until its switch has been out for 5 s, a key's fit assumes its sensor
  reads 2048 at zero field. Rev 1's sensors measured so far are within 14
  (actuation off by up to 0.07 mm); the datasheet allows 50 (up to 0.3 mm).
  A sensor more than 40 off can't tell its switch is out, so it never
  learns its own zero field either.
- The percentages follow the magnet model. They haven't been checked against
  real millimetres yet, so they're consistent from key to key, but maybe not
  exact.
- The bottom-out only grows: one unusually hard press stretches it until
  `&recal`. Before its first full press, a key assumes a magnet ratio
  (r = 1.7; rev 1 measures 1.77–2.03). A switch below that never learns its
  bottom-out and presses a little late.
- The noise floor assumes noise like rev 1's. Shocks are bigger (desk
  bangs moved readings ±25 counts), and a mouse key at 0% presses at ~24
  counts. None seen so far.
- A switch whose magnet reads within 40 of zero field at rest would count as
  missing.

Costly:

- A scan takes ~0.6 ms (settles and conversions), but the hardware does
  it: the system timer's interrupt starts each scan, a TIMER times each
  settle and starts the SAADC through a PPI channel, and the SAADC's
  interrupt steps the columns. The CPU is free meanwhile, and a busy thread
  only delays processing, not the scans. Before, busy-waiting through
  Zephyr's ADC driver, a scan cost ~0.6 ms of CPU per millisecond, and 1–2%
  of scans started up to ~1 ms late while typing.
- nRF52840 errata 241 and 276: stopping or disabling the SAADC with
  several channels on leaves ~0.4 mA flowing. Zephyr's driver did that
  after every read. The scan never stops it, and the one STOP, which drops
  what calibration leaves behind, comes before any channel is on. Not
  measured either way.
- The battery is read between scans, as a fourth channel next to the
  rows (alone, with BURST on, it would hit erratum 212). The scans pause
  for about a millisecond per reading, and a level takes six.
- No sleep (below).

## Choices worth knowing

- **No sleep.** Analog keys can't wake the board from System OFF. When idle
  it scans at 100 Hz after 10 s (0.3 mA of sensor current instead of 3.2).
  Only the low-battery cutoff uses System OFF; reset, the
  power switch or USB power wakes it.
- **Charging at 100 mA** (P0.13 low; the XIAO's default is 50 mA). The
  charger stops after ~10 h, so a plug-in tops up ~1.1 Ah instead of ~0.5 Ah.
  To go back to 50 mA, remove the `charge-current` hog in
  `boards/xiao_ble_nrf52840_zmk.overlay`. The nRF54's XIAO charges at 300 mA
  up to 4.15 V (`&pmic_charger` in its overlay) and stops after 7 h, so a
  plug-in tops up ~2 Ah.
- **The battery divider stays on** (P0.14 held low, ~2.8 µA): Seeed warns
  that P0.14 must be low while charging, and ZMK's driver would let go of it
  between samples.
- **The low-battery cutoff** is at 3.1 V, which leaves about a tenth of a
  P30B unused, and at 3.3 V (a fifth) on the nRF54, whose readings sink
  with the cell below that. What hangs off the cell directly stays powered
  after it: the touch ID board on J8 and the unused LED driver (~3 µA). The
  cell's protection IC (3.0 V ±50 mV) is only the backstop.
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
scan. This module times the settle in hardware (a TIMER, then PPI to the
SAADC), reads a column's rows in one SAADC scan, and starts every scan from
the system timer's interrupt, with the CPU free.

**Calibration.**

| | This module | Pete's | cr3e's |
|---|---|---|---|
| Before calibrating | types; presses early until a key has bottomed out once | nothing presses, unless values are in devicetree | heights are off until min/max are in devicetree |
| How | by itself while typing; `&hall_cal` | shell: press every key once, then save | debug build prints readings; copy min/max into devicetree |
| Key held at boot | keeps a wrong rest until a restart or `&hall_cal` | pressed | pressed |
| Drift | rest follows (SAADC offset drift too); SAADC calibrated once | none; SAADC calibrated once | none; SAADC calibrated at enable |
| Magnet polarity | per key, automatic | one flag for the matrix, found while calibrating | per group, set by hand |
| Dead sensor | never presses, logged | not detected | not detected |
| Switch swapped while on | silent until held down 3 s | fine if it matches the calibration | fine if it matches the calibration |
| Noise | per-key noise sets the shallowest press and release | per-key noise sets the minimum hysteresis; a press needs 2 scans in a row | 50 Hz low-pass on every key (~4.5 ms delay) |
| Presses in one scan | deepest first | scan order | scan order |
| Kept in flash | bottom-out and polarity per key, zero field once measured | rest, bottom-out and noise per key | nothing |
| Depth for behaviors | yes, set before the press goes out | no | heights as input events |

With magnets whose reading falls on a press, a sensor that drops out reads
as a held key in both: Pete's inverts the whole matrix (0 V becomes full
scale), and cr3e's clamps the height to 0. Pete's `trigger-percentage` is a
share of the reading, not of the travel like `actuation-percent` here: 50%
is ~2.6 mm of 3.5 on these switches.

**Mouse.** cr3e's mouse forwarder gets the full travel, since it never
needs a key press, but it needs a second keymap of input processors for
each layer. `&ax` is a behavior in the normal keymap, and its keys press at
their own depth on their layer. Neither module has a low-battery cutoff,
and ZMK doesn't either.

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

- The keyboard with nRF54LM20A XIAOs works as a split, but isn't in daily use
  yet (PLAN-nRF54.md).

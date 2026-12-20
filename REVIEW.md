# Reuse and simplification review

The first section of PLAN.md, done 2026-12-19. Delete together with PLAN.md.

Read in full, code and not just READMEs:
- petejohanson/analog-matrix-module @ a2c73ed (2026-02-24), plus the unmerged
  `adv-features-thunderdome` branch (two-key SOCD). All four forks equal main.
- cr3eperall/zmk-feature-hall-effect @ 5ecb125 (2026-03-12).
- Found while searching: Palpatineli/zmk-depth-mod @ fe3edea (2026-11-15, one
  commit), a scanner for the same wiring as ours.
- ZMK main @ 603bc3c (2026-12-06): still Zephyr 4.1, no low-battery cutoff.

## Verdict

- Keep all our pieces. None of the three covers what ours does, and none is
  a better base to build on.
- Correction to PLAN.md: cr3e's `he,kscan-direct-pulsed` *can* drive our
  wiring (one EN line per group, groups sharing the row channels). It still
  doesn't fit: it sleeps instead of busy-waiting for the settle time, runs on
  the system work queue, and its calibration is fixed numbers in devicetree.
- Two real problems in our code: `.gitignore` hides `thirzy/zephyr/module.yml`
  (never committed, so a fresh clone or the `private` backup can't build),
  and pulling a switch while powered can leave a key with a hair trigger or
  stuck down (confirmed in the sim).
- Upstream: a few bugs worth reporting once each is confirmed with a build or
  test. For Pete, ask in an issue whether he wants our wiring mode before
  writing any PR.

## Piece by piece

### Scan driver (kscan_hall_matrix.c)

- Pete's HE driver selects sensors by configuring the select pin as an input,
  and deselects with `GPIO_DISCONNECTED` (zmk_kscan_he_matrix.c:51, 63). That
  only means something through his `zmk,gpio-mux` virtual GPIO, which drives
  mux address lines. A plain EN pin set as an input floats, and our pull-down
  keeps the sensors off. There's no settle wait between select and read
  either. Confirmed: no column-enable support.
- cr3e's `he,kscan-direct-pulsed` with `pulse-read` turns one group's EN on,
  waits, reads that group's channels in one SAADC scan, and turns it off
  (kscan_direct_pulsed.c:149-190). With groups = columns, that's our wiring.
  But:
  - the wait is `k_usleep` (line 163). It rounds up to the 30.5 µs kernel
    tick, so a 50 µs settle keeps a column on for ~60-90 µs, and every scan
    sleeps six times inside the system work queue
  - every key's height goes through the input subsystem on every scan (18
    events per ms per half)
  - scan times are whole ms, and a late scan is caught up with back-to-back
    scans
  - with `CONFIG_PM_DEVICE` (our cutoff turns it on through
    `ZMK_PM_SOFT_OFF`), init skips the pin setup and waits for a resume. I
    didn't check whether ZMK ever sends one.
- depth-mod's scanner is closest to ours (busy-wait settle, own thread, no
  catch-up). But it needs ADC channel ids 0..n-1 (ZMK's battery driver owns
  channel 0 on our board), calibrates the SAADC once, and skips kscan by
  raising key events itself (plus a ZMK patch for its other features).
- Decision: keep ours.

### Key logic and calibration (hall_keys.c)

| | Ours | Pete | cr3e |
|---|---|---|---|
| Before calibrating | types; presses early until a key bottoms out | nothing presses (his test checks this) | heights wrong until min/max are in devicetree |
| Calibrating | runs by itself, plus `&hall_cal` | shell: press every key once, then save | debug build prints readings; copy min/max into devicetree |
| Held at boot | becomes rest, fixed 0.3 s after release | reads as pressed | reads as pressed |
| Drift | rest follows; SAADC recalibrated every 5 min | none; SAADC calibrated once | none; SAADC calibrated at enable |
| Magnet polarity | per key, automatic | one flag for the whole matrix | per group, set by hand |
| Dead sensor | detected, released, logged, recovers | not detected | not detected |
| Noise | fixed margins; two scans to learn a range | per-key p-p as minimum hysteresis; a press needs 2 scans | 50 Hz low-pass on every key (~4.5 ms delay) |
| Several presses in one scan | deepest first | scan order | scan order |
| Kept in flash | range and polarity per key | rest, bottom, noise per key, on command | nothing |
| Depth for other code | yes, published before the presses | no | heights as input events |

- With magnets whose reading falls on a press, a sensor that drops out reads
  as a key held down in both: Pete inverts the whole matrix (0 becomes full
  scale), cr3e clamps the height to 0. Our north-pole-down switches fail safe
  in both. Ours handles either polarity.
- Pete's `trigger-percentage` is a share of the *reading*, counted from
  bottom-out (zmk_analog_matrix.c:424-430). His docs count it from the top.
  On our switches, 50% of the reading is ~2.6 mm of 3.5. At 88-89, which the
  build check allows, the release point falls below rest and a pressed key
  never releases.
- cr3e's extra actuation points never fire: in
  input_processor_adjustable_actuation.c:132-148, every loop pass ends in
  `break` or `continue` before their code. Only the plain pass-through to the
  keymap works.
- Decision: keep ours. It's the main reason to keep our own module. Moving it
  into either repo would replace their calibration core, not extend it.

### Analog mouse (`&amv` / `&asc`)

- Pete: nothing.
- cr3e's mouse forwarder: speed grows linearly with depth inside a fixed
  working area, multiplied by an optional ramp over time, sent from a 1 ms
  loop on the system work queue. It gets the full travel because it never
  needs a key press, but it needs a second "HE keymap" for every layer, kept
  in step with the ZMK keymap by hand.
- depth-mod binds a behavior in the normal keymap that feeds cr3e's
  forwarder, the same idea as our `&amv`.
- Decision: keep ours. For step 8, borrow the optional time ramp.

### `&hall_cal`

Nothing comparable. Pete's calibration needs the shell, and a missing sensor
blocks it forever unless masked out. cr3e and depth-mod need a rebuild. Keep.

### Battery cutoff

Nothing in either module, nor in ZMK main, and no open ZMK PR. Keep. It's
still a candidate for a small standalone module later.

### One-shot wipe (step 1)

Nothing existing. Open ZMK PR #3213 adds "hold a key at boot to reset
settings or enter the bootloader". With our driver, that can't work: a key
held at boot becomes its rest and never presses. Fine today, but a trade-off
to know about.

## Problems in our code

1. `.gitignore` lists `zephyr/`, `zmk/`, `modules/` and so on without a
   leading `/`, so `zephyr/` also matches `thirzy/zephyr/`. `module.yml` was
   never committed, and without it Zephyr rejects `thirzy/` as an extra module
   (zephyr/scripts/zephyr_module.py:769). Fix: anchor those lines (`/zephyr/`
   etc.) and commit the file.
2. A switch pulled out while powered. Sim runs (a scratch copy of
   tests/hall_keys/sim.c, not committed):
   - out 6 s and back in, range learned: rest stays at zero field, and the
     next keystroke presses at 0.9 mm instead of 2.0
   - out 1 s and back in, range not learned yet: the key is stuck down at
     rest, and `&hall_cal` doesn't free it (it keeps the rest of pressed keys)
   - missing at boot, put in later: the polarity guessed from noise can be
     wrong, and after one held keystroke the key is stuck down. `&hall_cal`
     doesn't help here either.

   Only a reboot clears the stuck cases, and a stuck key keeps that half
   scanning at the active rate (~3 mA instead of ~0.3 mA of sensor current).
   Pete and cr3e don't have this problem because their calibration never
   moves, but they need recalibrating after a swap anyway.

   A small fix: a key that sits still within `NO_MAGNET_BAND` of zero field
   counts as "no switch" and never presses, like a dead sensor. Once it
   settles away from zero field again, it takes a new rest and polarity, as
   the dead-sensor recovery does. Also let `&hall_cal` re-measure every key,
   releasing held ones first. Add the three cases to the sim.

## Upstream

Found by reading. Confirm each with a build or test before filing.
- Pete: `trigger-percentage` docs vs code; keys that never release at 88-89;
  the build-check message says 95 while it checks 90; with value inversion, a
  dead sensor reads as pressed.
- cr3e: the unreachable code for extra actuation points; `(2 << resolution)
  - 1` should be `(1 << resolution) - 1` (adc_direct.c:50,
  adc_multiplexer.c:52); the rapid trigger never sets `enabled` on its
  `malloc`ed key states; `k_usleep` for the sensor turn-on wait.
- Contributing our work: Pete is ZMK's lead maintainer, so his module is the
  likely long-term home for analog matrices. Open an issue that describes our
  wiring (EN per column, shared rows, settle time) and the self-running
  calibration, and ask whether he'd want a column-enable mode with
  `settle-us`, or more. Write code only if he says yes. Until then, our own
  `zmk-hall-matrix` module (PLAN.md's "later") is the realistic home. For
  cr3e, nothing beyond the fixes: its design (every reading through the input
  subsystem, fixed calibration) is too different.

## Effect on the steps

- New, before step 1: the `.gitignore` fix, the switch-swap fix, and the
  simplifications below.
- 1, 4, 6, 7: unchanged. No repo models travel (Pete uses reading shares,
  cr3e a polynomial fitted to one switch, depth-mod reading shares), and
  cr3e's per-layer HE keymap is a heavier version of step 6. Smoothing only
  the mouse keys keeps typing free of cr3e's ~4.5 ms filter delay.
- 2: write the log lines in a fixed, machine-readable form, so the table
  script stays a few lines (depth-mod writes comma-separated lines, cr3e
  fixed-width digits). Also log the longest scan and any overruns (depth-mod
  does). The TIMER + PPI decision needs those numbers.
- 3: optionally try two SAADC reads per column, averaged. SAADC oversampling
  is out: Zephyr allows it only for single-channel reads
  (adc_nrfx_saadc.c:410), and we read 3 rows at once.
- 5: also use each key's σ for the minimum hysteresis, as Pete uses his
  noise figure. σ can replace `STILL_BAND`, `MIN_RELEASE` and
  `MIN_HYSTERESIS`, which are tuned to rev 1's noise, so hall_keys.c gets
  less board-specific.
- 8: include cr3e's optional time ramp in what gets tuned.

## Simplification

All four from the plan: yes.
- LED driver: drop `drivers/led_matrix.c`, its header, binding and Kconfig
  block, LED_EN and `sense-edge-mask` in both overlays, the cutoff's call, and
  `CONFIG_THIRZY_LED_MATRIX=n`. Trap: add `&xiao_i2c { status = "disabled"; }`.
  The board turns I2C on by default on D4/D5, which are COL5/COL4 on the left
  half; today only the left overlay's pin move avoids the clash. The chip
  powers up in software shutdown, so it stays off without any code (unless
  an earlier firmware turned it on and the cell stayed connected). When LEDs
  come back, start from Zephyr's own driver (zephyr/drivers/led/is31fl3733.c).
  It needs a small wrapper: it leaves software shutdown at init, and its LED
  writes are lost while the LED switch holds the chip in hardware shutdown.
- `mouse_split`: drop the `split_inputs` node, the left overlay's part and the
  right's `mouse_split_listener`. The "not reg 0" workaround goes with it.
  `analog_mouse` and `&amv`/`&asc` stay in thirzy.dtsi: the keymap is built
  for both halves and needs them there.
- Settle sweep: drop it. Its result is already in the `settle-us` text in the
  kscan binding. For step 3, vary `settle-us` by rebuilding and read σ from
  step 2's logging.
- `scrlk_*`, `msc_tick`, `SCRL_TICK_*`, `msc_tick_listener`: nothing binds
  them. Drop them, along with the `&msc_tick` comment in config/thirzy.conf.

Extra:
- `kb_zmk_ps2_mouse_trackpoint_driver/` (Kyria) is still on disk, along with
  its `.gitignore` line. Both can go; `west update` on the kyria-rev3 branch
  fetches it again.
- The README's bring-up table (brief §10) is mostly done. Shrink it in
  step 9.

## Licenses

- cr3e: MIT, with a LICENSE file.
- Pete: no LICENSE file, but the driver files carry
  `SPDX-License-Identifier: MIT` with his copyright, so copying one with its
  header is fine. The HE shell and the tests are Apache-2.0 (from Zephyr).
  Asking him to add a LICENSE file is still worth it.
- depth-mod: MIT.
